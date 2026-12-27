#ifndef CONFIG_H
#define CONFIG_H

#define DELIMITER " | "
#define MAX_BLOCK_OUTPUT_LENGTH 60
#define CLICKABLE_BLOCKS 1
#define LEADING_DELIMITER 0
#define TRAILING_DELIMITER 0

#define SB "/home/abbas/programs/dwmblocks-async/functions/bin/scripts"

// X(icon, cmd, interval, signal)
#define BLOCKS(X) \
    X("", SB "/sb-media",      2,  7) \
    X("", SB "/sb-mem",        5,  1) \
    X("", SB "/sb-cpu",        5,  5) \
    X("", SB "/sb-gpu",        5,  6) \
    X("", SB "/sb-battery",    30, 2) \
    X("", SB "/sb-brightness", 0,  11) \
    X("", SB "/sb-volume",     0,  10) \
    X("", SB "/sb-network",    15, 3) \
    X("", SB "/sb-ai",         300, 8) \
    X("", SB "/sb-clock",      60, 4)

#endif // CONFIG_H
