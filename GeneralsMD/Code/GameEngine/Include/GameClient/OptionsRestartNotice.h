#pragma once

#include "Common/OptionsCatalog.h"
#include <map>
#include <vector>

// The menu can be reopened many times before the next launch. Most setters change
// what the menu shows even when the resource still uses its original value.
class OptionsRestartNotice
{
public:
	void record( const OptionDef &option, Int previous, Int selected )
	{
		if( option.apply != APPLY_RESTART || selected == previous )
			return;

		// Called before the setter. Returning to the value in use needs no restart.
		const auto active = m_active.emplace( &option, option.get() ).first;
		if( selected != active->second )
			m_pending.push_back( &option );
	}

	// Keep only catalog references across a resolution change, never windows.
	std::vector<const OptionDef *> take()
	{
		std::vector<const OptionDef *> result;
		result.swap( m_pending );
		return result;
	}

private:
	std::map<const OptionDef *, Int> m_active;
	std::vector<const OptionDef *> m_pending;
};

void ShowOptionsRestartNotice();
