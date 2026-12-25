#pragma once

#include "Suevite/Core/UUID.h"

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Suevite {

	// Distinct UUIDs in the order they were added, with constant-time membership and removal. Used wherever that order is
	// observable (root entities, rebuilds, destruction), so it must never follow hash order, which differs between standard
	// libraries.
	class UuidList
	{
	public:
		// Adds a valid UUID at the end; one already in the list keeps its place (false).
		bool Insert(UUID uuid)
		{
			if (!uuid.IsValid() || m_Positions.contains(uuid))
				return false;
			// Order first: if the map insert throws, the UUID is only listed twice, never lost.
			m_Order.push_back(uuid);
			m_Positions.emplace(uuid, m_Order.size() - 1);
			return true;
		}
		bool Erase(UUID uuid)
		{
			const auto it = m_Positions.find(uuid);
			if (it == m_Positions.end())
				return false;
			// A hole, closed by the next Items: removing thousands in a row stays linear.
			m_Order[it->second] = UUID(0);
			m_Positions.erase(it);
			return true;
		}
		bool Contains(UUID uuid) const { return m_Positions.contains(uuid); }
		size_t Size() const { return m_Positions.size(); }
		bool Empty() const { return m_Positions.empty(); }
		void Clear()
		{
			m_Positions.clear();
			m_Order.clear();
		}
		// The members in order. Valid until the list changes.
		const std::vector<UUID>& Items() const
		{
			if (m_Order.size() != m_Positions.size())
			{
				std::erase(m_Order, UUID(0));
				for (size_t i = 0; i < m_Order.size(); i++)
					m_Positions[m_Order[i]] = i;
			}
			return m_Order;
		}
		// Empties the list and returns its members in order.
		std::vector<UUID> Take()
		{
			Items();
			std::vector<UUID> order = std::move(m_Order);
			Clear();
			return order;
		}

	private:
		// Closing holes changes neither the members nor their order.
		mutable std::vector<UUID> m_Order;
		mutable std::unordered_map<UUID, size_t> m_Positions;
	};

}
