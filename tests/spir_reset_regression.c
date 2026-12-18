/* SPI RAM reset keeps the configured size: disabled stays disabled, and a
** smaller chip after a larger one keeps its own mask and 2-byte addressing. */
#include "cu_spir.h"
#include <stdio.h>
void print_error(char const* f, ...){ (void)f; }
int main(void)
{
 cu_state_spir_t* s;
 cu_spir_set_size(4U); cu_spir_reset(0U); s = cu_spir_get_state();
 if (s->size != 262144U){ puts("FAIL: 4 banks after reset"); return 1; }
 cu_spir_set_size(0U); cu_spir_reset(0U);
 if (s->size != 0U){ puts("FAIL: disabled SPI RAM re-enabled by reset"); return 1; }
 cu_spir_set_size(1U); cu_spir_reset(0U);
 if (s->size != 65536U || s->addr_bytes != 2U){ puts("FAIL: 64K chip after larger chip"); return 1; }
 puts("PASS: SPI RAM reset preserves configured size and addressing");
 return 0;
}
