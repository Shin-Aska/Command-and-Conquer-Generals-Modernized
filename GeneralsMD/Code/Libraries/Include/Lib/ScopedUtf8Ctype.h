/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once
#ifndef _WIN32
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>			// where macOS declares newlocale/uselocale
#endif

// A thread-local character locale for UTF-8 filenames and wide string formatting.
// The shared locale lives for the process lifetime. Avoid changing setlocale().
inline locale_t utf8CtypeLocale( void )
{
	// C++11 magic statics: initialised once, thread-safely, on first use.
	static locale_t loc = []() -> locale_t
	{
		static const char *const names[] = { "en_US.UTF-8", "UTF-8", "C.UTF-8" };
		for (size_t i = 0; i < sizeof( names ) / sizeof( names[0] ); ++i)
		{
			locale_t l = ::newlocale( LC_CTYPE_MASK, names[i], (locale_t)0 );
			if (l != (locale_t)0)
				return l;
		}
		return (locale_t)0;
	}();
	return loc;
}

// Restore the original locale on every exit path.
class ScopedUtf8Ctype
{
public:
	ScopedUtf8Ctype() : m_previous( (locale_t)0 )
	{
		const locale_t utf8 = utf8CtypeLocale();
		if (utf8 != (locale_t)0)
			m_previous = ::uselocale( utf8 );
	}
	~ScopedUtf8Ctype()
	{
		if (m_previous != (locale_t)0)
			::uselocale( m_previous );
	}
private:
	locale_t m_previous;
	ScopedUtf8Ctype( const ScopedUtf8Ctype & );
	ScopedUtf8Ctype &operator=( const ScopedUtf8Ctype & );
};
#endif
