#pragma once

#include "Suevite/Core/UUID.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Suevite {

	class Entity;

	enum class ComponentFieldKind : uint8_t
	{
		Number = 0,
		Integer,
		Boolean,
		String,
		Object,
		// An entity UUID (0 = none).
		Entity,
		// A variable-length array of objects described by ComponentFieldType::Element.
		List,
		// A string of ComponentInfo::EnumOptions.
		Enum // keep last: ComponentFieldType::ToString has one name per kind
	};

	struct ComponentObjectSchema;

	// The JSON type of a component field: one value of a kind (Count 0), an array of Count values of that kind
	// (vectors, colors, Euler degrees, boolean vectors, per-axis enums), or a List of up to MaxCount objects
	// whose fields Element describes.
	struct ComponentFieldType
	{
		ComponentFieldKind Kind = ComponentFieldKind::Number;
		uint8_t Count = 0;
		// List only: the largest accepted length and the shape of every element.
		uint32_t MaxCount = 0;
		std::shared_ptr<const ComponentObjectSchema> Element;
		// A quaternion serialized as three Euler degrees; property tracks interpolate its orientation with slerp.
		bool QuaternionRotation = false;

		static ComponentFieldType List(uint32_t maxCount, std::shared_ptr<const ComponentObjectSchema> element);

		// "number", "integer", "boolean", "string", "object", "entity" or "enum", with "[Count]" for an array;
		// "object[]" for a List.
		std::string ToString() const;
	};

	// The fields of one element of a List field (e.g. one Animator event). Elements may hold List fields of their own.
	struct ComponentObjectSchema
	{
		// Type name for tooling (the Lua class in Docs/suevite.d.lua), e.g. "AnimationEvent".
		std::string Name;
		std::vector<std::string> Fields;
		std::map<std::string, ComponentFieldType> FieldTypes;
		std::map<std::string, std::vector<std::string>> EnumOptions;
		// Fields naming project assets and other entities, which the owning component declares as "List[].Field".
		std::vector<std::string> AssetFields;
		std::vector<std::string> EntityFields;
		// A string field whose value must differ between the list's elements (empty: none). Editors give the
		// elements they add or duplicate a fresh value; the owning component's Validate must reject duplicates (the
		// registry does not).
		std::string UniqueField;
		// A strictly ordered normalized time field. List edits insert into a free interval; moves keep key times.
		std::string NormalizedTimeField;
		// A default-constructed element as JSON: what an inspector's Add button appends. It passes the
		// component's checks once UniqueField is made unique.
		nlohmann::json Default;
	};

	// Uniform, name-based access to every serializable component. Scene files, prefabs, editor undo
	// snapshots, Lua (Entity:GetComponent/SetComponent) and the automation API all go through these
	// functions, so a component behaves identically everywhere.
	//
	// Deserialize merges: only keys present in the JSON are changed, and a missing component is added with
	// its defaults and the given keys (one construction, no separate update). Unknown keys, wrong value
	// types and values the component's rules reject fail with a descriptive error, leaving the entity
	// unchanged.
	struct ComponentInfo
	{
		// Name used in files and APIs, e.g. "Transform", "RigidBody".
		std::string Name;
		// Core components (Tag, Transform) exist on every entity and cannot be added or removed.
		bool IsCore = false;
		// The only fields property tracks may animate ("List[].Field" as in AssetFields); nullopt is all of them. Physics
		// configuration lists what physics applies in place: any other field rebuilds the body, character, joint or ragdoll
		// when it changes (ending its contacts or resetting its rest pose), or starts or ends a ragdoll. Empty for what
		// tracks must not touch: PropertyAnimation itself, a Prefab's tracking and a Script.
		std::optional<std::vector<std::string>> AnimatableFields;
		bool SupportsPropertyAnimation() const { return !AnimatableFields || !AnimatableFields->empty(); }
		// The top-level fields a network session sends whenever they change (Network/ReplicationSchema), in wire order;
		// a client receives the rest only when the entity spawns. Changing a list changes the wire format, which the
		// session's schema hash catches (peers built from different lists refuse each other).
		std::vector<std::string> ReplicatedFields;

		std::function<bool(Entity)> Has;
		// Adds a default-constructed component if missing.
		std::function<void(Entity)> Add;
		std::function<void(Entity)> Remove;
		std::function<nlohmann::json(Entity)> Serialize;
		// Returns false and fills outError on invalid input.
		std::function<bool(Entity, const nlohmann::json&, std::string& outError)> Deserialize;
		// Field names accepted by Deserialize, for error messages and tooling.
		std::vector<std::string> Fields;
		// JSON type of each field, for tooling (component.types, the Lua type definitions).
		std::map<std::string, ComponentFieldType> FieldTypes;
		// Valid values of string-enum fields (e.g. RigidBody "Type"), for inspectors and validation messages.
		std::map<std::string, std::vector<std::string>> EnumOptions;
		// Fields naming project assets; persistence and move commands share this declaration. "List[].Field" names a
		// field of every element of a list field, at any depth (see ForEachFieldValue).
		std::vector<std::string> AssetFields;
		// Adds the entity's AssetFields values, without going through JSON: fast enough for every entity of a large scene. The
		// entity must have the component. Empty without AssetFields, and for Prefab (nothing caches prefab files).
		std::function<void(Entity, std::unordered_set<std::string>&)> CollectAssets;
		// Fields that hold an entity UUID (collected from the field list; "List[].Field" as above). Tools may let users
		// name entities there (see component.set), and inspectors show an entity picker. What 0 means is each field's own:
		// in a list element it is the entity holding the list, so nothing may write it there for a reference that is lost.
		std::vector<std::string> EntityFields;
		// Rewrites the component's entity references (e.g. Joint "ConnectedEntity") through the map;
		// references not in the map are kept, except that a copied prefab instance gives members it did not copy
		// fresh IDs. Empty for components without EntityFields, except Prefab, which remaps its Members.
		std::function<void(Entity, const std::unordered_map<UUID, UUID>&)> RemapEntityReferences;
	};

	// Visits the values a ComponentInfo::AssetFields or EntityFields entry names in a component's JSON: the top-level field,
	// or for "List[].Field" that field of every object element of the list, at any depth ("Tracks[].Keys[].Asset"), with a
	// label such as "Tracks[2].Keys[0].Asset" for messages. Returns whether the field (or the first list) is present; absent
	// element fields and non-object elements are skipped. Values are passed as they are (malformed ones included).
	template<typename Json, typename Visit>
	bool ForEachFieldValue(Json& component, const std::string& field, Visit&& visit, const std::string& prefix = {})
	{
		if (!component.is_object())
			return false;
		const size_t list = field.find("[].");
		if (list == std::string::npos)
		{
			auto value = component.find(field);
			if (value == component.end())
				return false;
			visit(*value, prefix + field);
			return true;
		}
		const std::string listName = field.substr(0, list);
		const std::string element = field.substr(list + 3);
		auto items = component.find(listName);
		if (items == component.end() || !items->is_array())
			return false;
		for (size_t i = 0; i < items->size(); i++)
		{
			std::string label = prefix + listName;
			label.append("[").append(std::to_string(i)).append("].");
			ForEachFieldValue((*items)[i], element, visit, label);
		}
		return true;
	}

	class ComponentRegistry
	{
	public:
		static const std::vector<ComponentInfo>& GetAll();
		static const ComponentInfo* Find(std::string_view name);
		// Comma-separated list of component names, for error messages.
		static std::string GetNameList();

		// Adds the component if needed and merges the JSON into it; on failure the entity is unchanged.
		static bool AddOrPatch(Entity entity, std::string_view name, const nlohmann::json& data, std::string& outError);

		// Entities copied with fresh UUIDs (prefab instances, duplicated trees) keep references to the
		// originals; this points references to entities in the copied set (old UUID -> new UUID) at the copies.
		static void RemapEntityReferences(Entity entity, const std::unordered_map<UUID, UUID>& remap);
	};

}
