/* The ST reset handler initializes data/BSS and calls __libc_init_array.
 * No hosted crt0, stdio descriptors or pre-main board hooks are required. */
void _init(void) {}
