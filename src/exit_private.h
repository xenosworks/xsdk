#ifndef XSDK_EXIT_PRIVATE_H
#define XSDK_EXIT_PRIVATE_H

// From then on, however the title ends (exit, a return from main, a signal), it starts the .xex at xam_path, a path
// XAM takes, in place of the dashboard.
void xsdk_exit_set_launch(const char *xam_path);
// Ends the title as exit(EXIT_SUCCESS) does, then starts the .xex at xam_path.
_Noreturn void xsdk_exit_launching(const char *xam_path);

#endif
