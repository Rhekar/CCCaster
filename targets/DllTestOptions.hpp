#pragma once

#include <cstdlib>
#include <cstring>

// Experimental options read from the environment. Logging builds turn them on by
// default; set the variable to 0 to turn one off. Other builds need it set to enable.
inline bool testOptionEnabled ( const char *name )
{
    const char *value = std::getenv ( name );

    if ( ! value )
    {
#ifdef LOGGING
        return true;
#else
        return false;
#endif // LOGGING
    }

    return std::strcmp ( value, "0" ) != 0;
}

// Diagnostics (traces and profiles): only in logging builds, where defaultOn decides whether
// they run without the variable set. Other builds never run them.
inline bool diagnosticOptionEnabled ( const char *name, bool defaultOn )
{
#ifdef LOGGING
    const char *value = std::getenv ( name );

    if ( ! value )
        return defaultOn;

    return std::strcmp ( value, "0" ) != 0;
#else
    ( void ) name;
    ( void ) defaultOn;
    return false;
#endif // LOGGING
}

// Experiments that change behaviour on their own: off in every build unless the
// variable is set to something other than 0.
inline bool optInOptionEnabled ( const char *name )
{
    const char *value = std::getenv ( name );
    return value && std::strcmp ( value, "0" ) != 0;
}
