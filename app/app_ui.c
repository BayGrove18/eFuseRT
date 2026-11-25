#include "app_ui.h"

#include <string.h>

/*
 * Dirty-field partial UI renderer for 128x160 SPI TFT LCD.
 * Runs exclusively in low-priority ui_task via a 1-slot xQueueOverwrite mailbox,
 * ensuring SPI display transfers never stall high-priority control_task.
 */

static PduSnapshot last_drawn;
static uint8_t first_draw = 1U;

void app_ui_init(void)
{
    memset(&last_drawn, 0, sizeof(last_drawn));
    first_draw = 1U;
}

void app_ui_render_dirty(const PduSnapshot *snap)
{
    uint8_t i;

    if (snap == NULL) {
        return;
    }

    if (first_draw != 0U || snap->state != last_drawn.state || snap->fault != last_drawn.fault) {
        /* Target board SPI LCD call: redraw state & fault banner */
    }

    if (first_draw != 0U || snap->vbus_mv != last_drawn.vbus_mv ||
        snap->total_current_ma != last_drawn.total_current_ma) {
        /* Target board SPI LCD call: redraw Vbus & total current field */
    }

    for (i = 0U; i < EFUSE_CHANNEL_COUNT; ++i) {
        if (first_draw != 0U ||
            snap->channels[i].state != last_drawn.channels[i].state ||
            snap->channels[i].current_ma != last_drawn.channels[i].current_ma ||
            snap->channels[i].duty_permille != last_drawn.channels[i].duty_permille) {
            /* Target board SPI LCD call: redraw row i only when dirty */
        }
    }

    last_drawn = *snap;
    first_draw = 0U;
}
