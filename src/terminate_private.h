#ifndef XSDK_TERMINATE_PRIVATE_H
#define XSDK_TERMINATE_PRIVATE_H

// Has routine run when the title is ended from outside, before the kernel takes the display from it: on the console's
// thread, with the title's frozen, and the display and its engines still the title's, so it only tells XAM things.
void xsdk_terminate_before_display(void (*routine)(void));

// Takes both registrations out, if they're in, before the title exits by itself.
void xsdk_terminate_close(void);

#endif
