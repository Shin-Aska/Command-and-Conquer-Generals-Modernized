#pragma once

#include "Common/OptionsCatalog.h"
#include <cstring>
#include <map>
#include <string>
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
			m_pending.push_back( std::strcmp(option.iniKey, "Smoke") == 0 ? "GUI:OptionsRestartSmoke" : option.labelKey );
	}

	void recordAdapter( const std::string &active, const std::string &previous, const std::string &selected )
	{
		if( selected != previous && selected != active )
			m_pending.push_back("GUI:GraphicsAdapter");
	}

	// Only static label keys survive a resolution change, never windows.
	std::vector<const char *> take()
	{
		std::vector<const char *> result;
		result.swap( m_pending );
		return result;
	}

private:
	std::map<const OptionDef *, Int> m_active;
	std::vector<const char *> m_pending;
};

void ShowOptionsRestartNotice();
