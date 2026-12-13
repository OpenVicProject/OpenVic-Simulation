#pragma once

#include <utility>

#include "openvic-simulation/scripts/Condition.hpp"

namespace OpenVic {
	/* Test-only seam: ConditionNode's constructor is private to the condition parsing pipeline. */
	struct ConditionNodeTestAccess {
		static ConditionNode make(
			Condition const* condition, ConditionNode::value_t&& value, bool valid,
			HasIdentifier const* key_item = nullptr, HasIdentifier const* value_item = nullptr
		) {
			return ConditionNode { condition, std::move(value), valid, key_item, value_item };
		}

		static ConditionNode make_list(Condition const* condition, ConditionNode::condition_list_t&& children) {
			return make(condition, ConditionNode::value_t { std::move(children) }, true);
		}
	};
}
