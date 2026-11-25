#include "app_tasks.h"
#include "hal_board.h"

int main(void)
{
    hal_board_init_clocks();
    hal_board_init_peripherals();
    app_tasks_start();
    for (;;) {
    }
}
