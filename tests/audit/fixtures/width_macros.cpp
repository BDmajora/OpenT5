// Synthetic fixture for tools/audit_width_macros.py (original code, no engine types).
// HIBYTE/HIWORD/HIDWORD address the top part of an object from sizeof(). A `long`, `unsigned long` or pointer was 4 bytes
// in the 32-bit executable and is 8 here, so those macros read a different byte than they did. Lines that must be
// reported carry an EXPECT marker; all other lines stay silent.
#include <stdint.h>

// ---- pcompat.h's reference-returning forms are what the macros mean in this file until the block below ----------------
unsigned long BadHiByteLong(unsigned long address) { return HIBYTE(address); }          // EXPECT: HIGH_PART
unsigned BadHiWordLong(long value) { return (unsigned)HIWORD(value); }                  // EXPECT: HIGH_PART
unsigned BadHiDwordLong(unsigned long value) { return (unsigned)HIDWORD(value); }       // EXPECT: HIGH_PART
int BadSignedHiByte(long value) { return SHIBYTE(value); }                              // EXPECT: HIGH_PART
unsigned BadPointerHiDword(void *p) { return (unsigned)HIDWORD(p); }                    // EXPECT: HIGH_PART

unsigned GoodFixedWidth(uint32_t address) { return HIBYTE(address); }                   // a 4-byte object at both widths
unsigned GoodInt(int value) { return (unsigned)HIWORD(value); }
unsigned GoodLongLong(long long value) { return (unsigned)HIDWORD(value); }              // 8 bytes in the exe as well
unsigned GoodFixedIndexOnLong(unsigned long address) { return BYTE2(address); }          // byte 2 is byte 2 at either width
unsigned GoodLowOfLong(unsigned long address) { return (unsigned)LODWORD(address); }
unsigned GoodMarked(unsigned long address) { return HIBYTE(address); } // audit:size-ok fixture: the value is a 64-bit quantity here

// ---- the engine's q_shared.h definitions (pointer arithmetic on the object's address) ----------------------------------
#undef HIBYTE
#undef HIWORD
#undef HIDWORD
#undef SHIBYTE
#define QS_LAST_IND(x, part) (sizeof(x) / sizeof(part) - 1)
#define QS_BYTEn(x, n) (*((uint8_t *)&(x) + n))
#define QS_WORDn(x, n) (*((uint16_t *)&(x) + n))
#define QS_DWORDn(x, n) (*((uint32_t *)&(x) + n))
#define QS_SBYTEn(x, n) (*((int8_t *)&(x) + n))
#define HIBYTE(x) QS_BYTEn(x, QS_LAST_IND(x, uint8_t))
#define HIWORD(x) QS_WORDn(x, QS_LAST_IND(x, uint16_t))
#define HIDWORD(x) QS_DWORDn(x, QS_LAST_IND(x, uint32_t))
#define SHIBYTE(x) QS_SBYTEn(x, QS_LAST_IND(x, int8_t))

unsigned long QsBadHiByteLong(unsigned long address) { return HIBYTE(address); }        // EXPECT: HIGH_PART
unsigned QsBadHiWordLong(long value) { return (unsigned)HIWORD(value); }                // EXPECT: HIGH_PART
unsigned QsBadHiDwordPtr(void *p) { return (unsigned)HIDWORD(p); }                      // EXPECT: HIGH_PART
int QsBadSignedHiByte(long value) { return SHIBYTE(value); }                            // EXPECT: HIGH_PART

unsigned QsGoodFixedWidth(uint32_t address) { return HIBYTE(address); }
unsigned QsGoodLongLong(long long value) { return (unsigned)HIDWORD(value); }
unsigned QsGoodMarked(unsigned long a) { return HIBYTE(a); } // audit:size-ok fixture: a is a 64-bit quantity here
