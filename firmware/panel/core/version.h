#ifndef PANEL_VERSION_H
#define PANEL_VERSION_H

/* The panel firmware's version. Raise it here, and only here, with every
 * release that the main board is to install. The application and the
 * bootloader say it in HELLO; tools/panel_image.py reads it and puts it in
 * panel.img (messages.md, "Firmware update"). */
#define PANEL_VERSION_MAJOR 0 /* 0-255 */
#define PANEL_VERSION_MINOR 1 /* 0-255 */

#endif
