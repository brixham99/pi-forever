/* fixvt - reset one virtual terminal to automatic switching and text mode.
 * Usage: fixvt [vt]   default vt 7. Never touches tty1's mode.
 * Used by Pi Forever's play.sh EXIT trap so a killed app cannot leave tty7 in KD_GRAPHICS. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/vt.h>
#include <linux/kd.h>

int main(int argc, char **argv) {
    int vt = argc > 1 ? atoi(argv[1]) : 7;
    if (vt < 2 || vt > 12) { fprintf(stderr, "fixvt: refusing vt %d\n", vt); return 2; }
    char path[32];
    snprintf(path, sizeof path, "/dev/tty%d", vt);
    int fd = open(path, O_RDWR | O_NOCTTY);
    if (fd < 0) { perror(path); return 1; }
    struct vt_mode a;
    memset(&a, 0, sizeof a);
    a.mode = VT_AUTO;
    if (ioctl(fd, VT_SETMODE, &a) < 0) perror("VT_SETMODE");
    if (ioctl(fd, KDSETMODE, KD_TEXT) < 0) perror("KDSETMODE");
    close(fd);
    return 0;
}
