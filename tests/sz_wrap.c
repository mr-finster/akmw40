#include "../third_party/z80/z80.h"
#define fprintf(...) ((void)0)
#include "../third_party/z80/z80.c"

uint8_t sz_get_f(z80* z) { return get_f(z); }
void sz_set_f(z80* z, uint8_t v) { set_f(z, v); }
void sz_irq(z80* z, uint8_t data) { z->int_pending = 1; z->int_data = data; process_interrupts(z); z->int_pending = 0; }
void sz_nmi(z80* z) { z->nmi_pending = 1; process_interrupts(z); z->nmi_pending = 0; }
