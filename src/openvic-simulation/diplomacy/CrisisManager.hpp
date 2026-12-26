#pragma once

#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/types/OrderedContainers.hpp"
#include "openvic-simulation/utility/Getters.hpp"

namespace OpenVic {
	struct CountryInstance;

	/* Minimal shared crisis state: per-state flashpoint tension lives on State; the crisis temperature
	 * and the set of interested powers are global and owned by value on InstanceManager. */
	struct CrisisManager {
	private:
		fixed_point_t PROPERTY(temperature);
		ordered_set<CountryInstance*> PROPERTY(interested_countries);

	public:
		/* `add_crisis_temperature`: clamps the resulting temperature to [0, 100]. */
		void add_crisis_temperature(fixed_point_t delta);
		/* `add_crisis_interest = yes`: registers the calling country as interested. */
		bool add_crisis_interest(CountryInstance& country);
		[[nodiscard]] bool has_crisis_interest(CountryInstance const& country) const;
	};
}
