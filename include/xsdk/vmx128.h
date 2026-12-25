#ifndef XSDK_VMX128_H
#define XSDK_VMX128_H

// Xenon's own vector instructions, each function one instruction on registers GCC picks; the rest of VMX is in GCC's
// altivec.h. Lanes and words count from 0 at the lowest address. Assembly may name v0 to v127; it may use v32 to v63
// freely, as GCC knows nothing of them, and must keep v64 to v127 (SCOPE.md, "Registers kept").

// The formats of xsdk_vpkd3d and xsdk_vupkd3d. A packed value of 32 bits is a vector's word 3, one of 64 its words 2
// and 3.
enum {
	XSDK_PACK_D3DCOLOR = 0,  // 32 bits, a value n of 0 to 255 as 1 + n / 2^23
	XSDK_PACK_SHORT2 = 1,    // 32 bits, a value n of -32767 to 32767 as 3 + n / 2^22
	XSDK_PACK_2101010 = 2,   // 32 bits, as SHORT2, and w as D3DCOLOR
	XSDK_PACK_FLOAT16_2 = 3, // 32 bits, half floats
	XSDK_PACK_SHORT4 = 4,    // 64 bits, as SHORT2
	XSDK_PACK_FLOAT16_4 = 5, // 64 bits, half floats
	XSDK_PACK_4202020 = 6,   // 64 bits, as SHORT2, and w as D3DCOLOR
};

// a.x * b.x + a.y * b.y + a.z * b.z in every lane. How the console rounds inside the sum isn't measured.
static inline __vector float xsdk_vmsum3fp(__vector float a, __vector float b)
{
	__vector float sum;
	__asm__("vmsum3fp128 %0,%1,%2" : "=v"(sum) : "v"(a), "v"(b));
	return sum;
}

// The same with a.w * b.w.
static inline __vector float xsdk_vmsum4fp(__vector float a, __vector float b)
{
	__vector float sum;
	__asm__("vmsum4fp128 %0,%1,%2" : "=v"(sum) : "v"(a), "v"(b));
	return sum;
}

// a * b, which without -mvmx128 GCC makes from a multiply-add and a constant.
static inline __vector float xsdk_vmulfp(__vector float a, __vector float b)
{
	__vector float product;
	__asm__("vmulfp128 %0,%1,%2" : "=v"(product) : "v"(a), "v"(b));
	return product;
}

// The rest are macros, as their numbers must be constants in the instruction. The sums in them only name a type, the
// argument's without its const.

// Words x, y, z and w of the vector, in that order.
#define xsdk_vpermwi(from, x, y, z, w)                                                                             \
	__extension__({                                                                                                \
		__vector unsigned int xsdk_result;                                                                         \
		__asm__("vpermwi128 %0,%1,%2" : "=v"(xsdk_result) : "v"(from), "n"((x) << 6 | (y) << 4 | (z) << 2 | (w))); \
		(__typeof__((from) + (from)))xsdk_result;                                                                  \
	})

// `into` with the lanes of `mask` (8 for x, 4 for y, 2 for z, 1 for w) from `from`, turned left by `rotate` words.
#define xsdk_vrlimi(into, from, mask, rotate)                                                     \
	__extension__({                                                                               \
		__vector unsigned int xsdk_result = (__vector unsigned int)(into);                        \
		__asm__("vrlimi128 %0,%1,%2,%3" : "+v"(xsdk_result) : "v"(from), "n"(mask), "n"(rotate)); \
		(__typeof__((into) + (into)))xsdk_result;                                                 \
	})

// `into` with the vector `from` packed to a 32-bit format in its word 3 - `shift`.
#define xsdk_vpkd3d_32(into, from, format, shift)                                                    \
	__extension__({                                                                                  \
		__vector unsigned int xsdk_result = (__vector unsigned int)(into);                           \
		__asm__("vpkd3d128 %0,%1,%2,1,%3" : "+v"(xsdk_result) : "v"(from), "n"(format), "n"(shift)); \
		(__typeof__((into) + (into)))xsdk_result;                                                    \
	})

// `into` with the vector `from` packed to a 64-bit format in its words 2 - `shift` and 3 - `shift`, `shift` 0 to 2.
#define xsdk_vpkd3d_64(into, from, format, shift)                                                    \
	__extension__({                                                                                  \
		__vector unsigned int xsdk_result = (__vector unsigned int)(into);                           \
		__asm__("vpkd3d128 %0,%1,%2,2,%3" : "+v"(xsdk_result) : "v"(from), "n"(format), "n"(shift)); \
		(__typeof__((into) + (into)))xsdk_result;                                                    \
	})

// The four floats of a packed value; a format of two gives 0 and 1 for z and w.
#define xsdk_vupkd3d(from, format)                                                          \
	__extension__({                                                                         \
		__vector float xsdk_result;                                                         \
		__asm__("vupkd3d128 %0,%1,%2" : "=v"(xsdk_result) : "v"(from), "n"((format) << 2)); \
		xsdk_result;                                                                        \
	})

#endif
