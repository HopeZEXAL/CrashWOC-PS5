#ifndef NW_CONSOLE_H
#define NW_CONSOLE_H

/* The console ports (CrashWOC-PS5, CrashWOC-Vita, CrashWOC-Switch) play alike: one controller, no keyboard, mouse,
 * window, clipboard or web browser. NW_CONSOLE hides what only a PC has; what differs between the consoles (their
 * button pictures, where bugs go) is named here. */
#if defined(__PROSPERO__) || defined(__vita__) || defined(__SWITCH__)
#define NW_CONSOLE 1
#else
#define NW_CONSOLE 0
#endif

#if defined(__SWITCH__)
#define NW_CONSOLE_PROMPTS NW_PROMPTS_NINTENDO
#else
#define NW_CONSOLE_PROMPTS NW_PROMPTS_PLAYSTATION
#endif

/* Bug reports for the console ports, all kept in one repository */
#define NW_CONSOLE_ISSUES "github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/issues"

#endif
