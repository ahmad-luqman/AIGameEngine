#include "Suevite/Asset/ImageUtils.h"

#include "Suevite/Asset/TextureSource.h"
#include "Suevite/Core/FileSystem.h"

#include <stb_image_resize2.h>
#include <stb_image_write.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace Suevite {

	namespace {

		// Empty when the encoder fails. `rgba` must hold width * height pixels.
		std::string EncodePng(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height)
		{
			std::string png;
			const int ok = stbi_write_png_to_func([](void* context, void* data, int size) { static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size)); },
												  &png, static_cast<int>(width), static_cast<int>(height), 4, rgba.data(), static_cast<int>(width * 4));
			return ok ? png : std::string();
		}

	}

	bool WritePng(const std::filesystem::path& path, const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height, std::string& outError)
	{
		if (rgba.size() < static_cast<size_t>(width) * height * 4)
		{
			outError = "pixel buffer is too small";
			return false;
		}
		const std::string png = EncodePng(rgba, width, height);
		if (png.empty())
		{
			outError = "could not encode '" + FileSystem::PathToUtf8(path) + "'";
			return false;
		}
		std::string error;
		if (!FileSystem::WriteTextFile(path, png, error))
		{
			outError = "could not write '" + FileSystem::PathToUtf8(path) + "': " + error;
			return false;
		}
		return true;
	}

	std::optional<ImagePreview> MakeImagePreview(const std::filesystem::path& path, uint32_t maxSide, size_t maxBytes, std::string& outError)
	{
		const std::string name = "'" + FileSystem::PathToUtf8(path) + "'";
		std::string error;
		std::optional<std::vector<uint8_t>> file = FileSystem::ReadBinaryFile(path, &error);
		if (!file)
		{
			outError = "cannot read " + name + ": " + error;
			return std::nullopt;
		}
		const Ref<TextureSource> source = TextureSource::LoadFromMemory(file->data(), file->size(), error);
		if (!source || source->Format != TextureFormat::RGBA8 || source->Width == 0 || source->Height == 0)
		{
			outError = "cannot decode " + name + ": " + (source ? std::string("not an 8-bit image") : error);
			return std::nullopt;
		}

		ImagePreview preview{ .Png = {}, .Width = source->Width, .Height = source->Height, .SourceWidth = source->Width, .SourceHeight = source->Height };
		const uint32_t longSide = std::max(source->Width, source->Height);
		constexpr std::array<uint8_t, 8> Signature = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
		if (longSide <= maxSide && file->size() <= maxBytes && file->size() > Signature.size() && std::equal(Signature.begin(), Signature.end(), file->begin()))
		{
			preview.Png = std::move(*file);
			return preview;
		}

		// How small a noisy picture must get to fit is only known by trying.
		for (uint32_t side = std::min(longSide, maxSide); side > 0; side -= (side + 3) / 4)
		{
			const double scale = static_cast<double>(side) / longSide;
			preview.Width = std::max(1u, static_cast<uint32_t>(std::lround(source->Width * scale)));
			preview.Height = std::max(1u, static_cast<uint32_t>(std::lround(source->Height * scale)));
			std::vector<uint8_t> scaled;
			if (preview.IsScaled())
			{
				scaled.resize(static_cast<size_t>(preview.Width) * preview.Height * 4);
				if (!stbir_resize_uint8_srgb(source->Pixels.data(), static_cast<int>(source->Width), static_cast<int>(source->Height), 0, scaled.data(), static_cast<int>(preview.Width), static_cast<int>(preview.Height), 0, STBIR_RGBA))
					break;
			}
			const std::string png = EncodePng(preview.IsScaled() ? scaled : source->Pixels, preview.Width, preview.Height);
			if (png.empty())
				break;
			if (png.size() <= maxBytes)
			{
				preview.Png.assign(png.begin(), png.end());
				return preview;
			}
		}
		outError = "cannot scale " + name + " down";
		return std::nullopt;
	}

	ImageCompareResult CompareImages(const TextureSource& actual, const TextureSource& reference, const ImageCompareOptions& options, bool makeDiffImage)
	{
		ImageCompareResult result;
		result.Width = actual.Width;
		result.Height = actual.Height;
		const size_t pixelCount = static_cast<size_t>(actual.Width) * actual.Height;
		result.SizeMatches = actual.Width == reference.Width && actual.Height == reference.Height && actual.Format == TextureFormat::RGBA8 &&
							 reference.Format == TextureFormat::RGBA8 && actual.Pixels.size() >= pixelCount * 4 && reference.Pixels.size() >= pixelCount * 4;
		if (!result.SizeMatches || pixelCount == 0)
			return result;

		if (makeDiffImage)
			result.DiffImage.resize(pixelCount * 4);

		size_t differing = 0;
		uint64_t deltaSum = 0;
		for (size_t i = 0; i < pixelCount; i++)
		{
			const uint8_t* a = actual.Pixels.data() + i * 4;
			const uint8_t* b = reference.Pixels.data() + i * 4;
			int delta = 0;
			for (int c = 0; c < 3; c++)
				delta = std::max(delta, std::abs(static_cast<int>(a[c]) - static_cast<int>(b[c])));

			deltaSum += static_cast<uint64_t>(delta);
			result.MaxDelta = std::max(result.MaxDelta, static_cast<uint8_t>(delta));
			const bool differs = delta > options.PixelThreshold;
			if (differs)
				differing++;

			if (makeDiffImage)
			{
				uint8_t* out = result.DiffImage.data() + i * 4;
				const auto gray = static_cast<uint8_t>(std::min(delta * 4, 255));
				out[0] = differs ? 255 : gray;
				out[1] = differs ? 0 : gray;
				out[2] = differs ? 0 : gray;
				out[3] = 255;
			}
		}

		result.MeanDelta = static_cast<double>(deltaSum) / static_cast<double>(pixelCount);
		result.DifferingPercent = 100.0 * static_cast<double>(differing) / static_cast<double>(pixelCount);
		result.Matches = result.DifferingPercent <= options.MaxDifferingPercent;
		return result;
	}

}
