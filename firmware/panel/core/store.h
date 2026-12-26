#ifndef PS_STORE_H
#define PS_STORE_H

/* The pad calibration in flash.
 *
 * Two copies in two sectors, each with a counter and a CRC-32. Saving erases
 * and writes the older copy only, so whenever the power fails, one of them is
 * whole: the new calibration or the one before it.
 *
 * Portable: no heap, no global state, no SDK. NOT PROVEN ON HARDWARE. */

#include "flash_dev.h"
#include "pads.h"

/* The newest whole copy. False, and the defaults, if there is none. */
bool store_load(const flash_dev *f, pad_cal cal[PADS_COUNT]);

/* One erase and one program: typically 45 ms, at most 403 ms (W25Q32JV). True
 * if the new copy reads back whole. */
bool store_save(const flash_dev *f, const pad_cal cal[PADS_COUNT]);

#endif
