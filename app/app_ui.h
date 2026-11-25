#ifndef EFUSE_APP_UI_H
#define EFUSE_APP_UI_H

#include "pdu_controller.h"

void app_ui_init(void);
void app_ui_render_dirty(const PduSnapshot *snap);

#endif /* EFUSE_APP_UI_H */
