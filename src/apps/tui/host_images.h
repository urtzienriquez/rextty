// What the rest of rextty uses from host_images.c (the file says what it does).
#ifndef REXTTY_APPS_TUI_HOST_IMAGES_H
#define REXTTY_APPS_TUI_HOST_IMAGES_H

// host_images.c: images sent on to the host terminal
static bool host_images_shown(void);
static void host_image_frame(Buffer *out, bool repaint);
// one whose pixels changed waits to be sent again: is it time, and the wait for events cut to it
static bool host_images_due(void);
static s32 host_images_timeout(s32 timeout);
static void host_image_finish(Buffer *out);

#endif
