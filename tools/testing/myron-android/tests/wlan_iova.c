#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <arpa/inet.h>
#include <stdio.h>
typedef uint32_t __be32, u32;
typedef uint64_t u64;
#define BIT_ULL(n) (UINT64_C(1) << (n))
#define be32_to_cpu(v) ntohl(v)
#define PAGE_ALIGNED(v) (!((v) & 4095))
static u64 of_read_number(const __be32 *p, unsigned n)
{
    u64 v = 0;
    while (n--)
        v = (v << 32) | ntohl(*p++);
    return v;
}

/* DRIVER FUNCTIONS */

int main(void)
{
    __be32 cells[12] = {0};
    u64 start = 0, size = 0;
    cells[0] = cells[6] = htonl(0xa50);
    cells[5] = htonl(0x88000000); cells[9] = htonl(0xb0000000);
    cells[11] = htonl(0x50000000);
    assert(!cnss_parse_iova_window(cells, 12, 0xa50, &start, &size));
    assert(start == 0x88000000 && size == 0x28000000);
    assert(cnss_parse_iova_window(cells, 11, 0xa50, &start, &size) == -EINVAL);
    assert(cnss_parse_iova_window(cells, 12, 0xa51, &start, &size) == -EINVAL);
    cells[6] = htonl(0xa51);
    assert(cnss_parse_iova_window(cells, 12, 0xa50, &start, &size) == -EINVAL);
    cells[6] = cells[0]; cells[11] = htonl(0x70000000);
    assert(cnss_parse_iova_window(cells, 12, 0xa50, &start, &size) == -ERANGE);
    cells[11] = htonl(0x50000000); cells[5] = htonl(0xb0000000);
    assert(cnss_parse_iova_window(cells, 12, 0xa50, &start, &size) == -ERANGE);
    cells[1] = htonl(1);
    assert(cnss_parse_iova_window(cells, 12, 0xa50, &start, &size) == -EINVAL);
    puts("PASS PCI endpoint ownership, MHI aperture, overflow and malformed reservations");
}
