#pragma once

#include "Suevite/Core/UUID.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Suevite {

	// Project-local identity index. Sidecars travel with assets; paths are hints, never replacement identities.
	// Main-thread only. Refresh is read-only; Ensure, Encode and Move may create metadata for existing assets.
	class AssetRegistry
	{
	public:
		explicit AssetRegistry(std::filesystem::path root = {});
		static std::optional<UUID> ParseID(std::string_view text, std::string& outError);
		static std::optional<UUID> ParseMeta(const nlohmann::json& data, std::string& outError);
		// Returns false on an incomplete scan, preserving the previous index. Invalid sidecars are
		// excluded and recorded per asset; unrelated valid assets remain available.
		bool Refresh(std::string& outError);
		const std::map<std::string, std::string>& GetProblems() const { return m_Problems; }
		const std::vector<std::string>& GetOrphans() const { return m_Orphans; }
		// Entries under Assets/ left out of the index for names no key can hold, as FileSystem::DescribePath text.
		const std::set<std::string>& GetSkipped() const { return m_Skipped; }
		std::optional<UUID> Ensure(const std::string& path, std::string& outError);
		std::string Find(UUID id) const;
		// The UUID of an asset path in the last scan (never creates metadata); nullopt for an asset without one.
		std::optional<UUID> FindID(const std::string& path) const;
		// Newly created project-relative sidecar paths, drained by hosts to acknowledge their own writes.
		std::vector<std::string> TakeWrittenPaths();
		// Matches canonical source paths, including legacy ./ paths and sub-asset (embedded image, imported material) references.
		bool ReferencesSource(const std::string& key, const std::string& source) const;
		// Converts a legacy path or UUID/path object to a path. Unknown IDs fail even if the hint exists.
		// preserveUnresolved retains a valid missing identity as an opaque asset-uuid:// key, never its hint.
		bool Decode(const nlohmann::json& value, std::string& path, std::string& outError, bool preserveUnresolved = false) const;
		static constexpr std::string_view UnresolvedPrefix = "asset-uuid://";
		static bool IsUnresolvedKey(std::string_view key) { return key.starts_with(UnresolvedPrefix); }
		// "unresolved asset UUID <id> (hint: <path>)" for an unresolved key (an IsUnresolvedKey one), with why that file has
		// no identity when this registry knows (a broken sidecar): the message Decode reports, for every consumer.
		std::string DescribeUnresolved(std::string_view key) const;
		// An unresolved key's UUID and path hint; nullopt for any other or a malformed key.
		static std::optional<std::pair<UUID, std::string>> ParseUnresolvedKey(std::string_view key);
		// Uses the last scan; batch writers refresh once before encoding their references. May create sidecars.
		bool Encode(const std::string& path, nlohmann::json& value, std::string& outError);
		// Deletes one source and its identity together; never leaves a reusable orphan on success.
		bool Remove(const std::string& path, std::string& outError);
		// Creates a folder under Assets/, with the folders above it; fails when something has that name.
		bool CreateFolder(const std::string& path, std::string& outError);
		// Deletes a folder under Assets/ and, with `recursive`, everything in it (links in it, not what they lead to). outRemoved
		// lists the files that are gone, also after a failure part way; outSkipped the entries no key can name, which go with
		// the rest. Identities follow at the next Refresh.
		bool RemoveFolder(const std::string& path, bool recursive, std::vector<std::string>& outRemoved, std::set<std::string>& outSkipped, std::string& outError);
		// Whether an asset key names something in a folder. Ask while the folder exists: a disk that ignores case settles spellings.
		bool ReferencesFolder(const std::string& key, const std::string& folder) const;
		bool ValidateMove(const std::string& from, const std::string& to, std::string& outError) const;
		bool Move(const std::string& from, const std::string& to, std::string& outError);

	private:
		std::string DescribeUnresolved(UUID id, const std::string& hint) const;
		std::optional<UUID> EnsureIndexed(const std::string& path, std::string& outError);
		// Replaces the index with a completed scan.
		void SetIndex(std::map<uint64_t, std::string> paths, std::map<std::string, std::string> problems = {}, std::vector<std::string> orphans = {}, std::set<std::string> skipped = {});
		bool CheckPath(const std::string& path, std::filesystem::path& absolute, std::string& outError, bool allowHash = false) const;
		// CheckPath for a folder, which may be written with a trailing separator; outFolder has none.
		bool CheckFolderPath(const std::string& path, std::filesystem::path& outFolder, std::string& outError, bool allowHash) const;
		std::filesystem::path m_Root;
		std::map<uint64_t, std::string> m_Paths;
		std::map<std::string, uint64_t> m_IDs;
		std::vector<std::string> m_WrittenPaths;
		std::map<std::string, std::string> m_Problems;
		std::vector<std::string> m_Orphans;
		std::set<std::string> m_Skipped;
		bool m_Indexed = false;
	};

}
