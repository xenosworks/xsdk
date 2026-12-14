#pragma once

// Sets the output mode a test's XEX name gives, for this run only: xsdk_test_640x576i.xex runs xsdk_test at
// 640x576i (_n after it for 4:3). A mode no cable setting stores, such as composite's 576i, can be tried this way; the
// kernel forgets it when the title ends. The widescreen setting it writes (cleared for _n) stays: run a widescreen
// name to put it back. A name with no mode in it changes nothing. Not for XAM's UI: XAM keeps the
// device it made for the mode it started on, and the Guide never drew after a switch, even to the mode already set
// (docs/HARDWARE.md, "Composite 480i and 576i").
void test_mode_from_name(void);
