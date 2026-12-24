/* ev3shutdown.c - the picture of a shutdown, and the command "shutdown [-r]"
 *
 * PID 1 stops the programs, unmounts the SD card and switches the brick off. It runs this
 * program for the picture. When somebody else runs it, it only asks PID 1.
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "bricked_anim.h"
#include "ev3led.h"
#include "lcd.h"

int main(int argc, char **argv) {
    int reboot_mode = strstr(argv[0], "reboot") != NULL;
    for (int i = 1; i < argc; i++)
        reboot_mode |= !strcmp(argv[i], "-r") || !strcmp(argv[i], "reboot") || !strcmp(argv[i], "--reboot");

    if (getppid() != 1) {
        if (kill(1, reboot_mode ? SIGTERM : SIGUSR1) == 0)
            return 0;
        perror("shutdown");
        return 1;
    }

    ev3_led_heartbeat(reboot_mode ? LED_ORANGE : LED_RED);
    if (lcd_open() == 0) {
        anim_shutdown_sequence();
        lcd_close();
    }
    if (!reboot_mode)
        ev3_c_led_set(LED_OFF, LED_OFF);
    return 0;
}
