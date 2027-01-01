/* Included after the production fragments by test_hid_service.py. */
static void report(uint8_t buttons, int x, int y, int wheel)
{
    uint16_t a = (uint16_t)x & 4095, b = (uint16_t)y & 4095;
    uint8_t data[] = {2, buttons, a, (a >> 8) | (b << 4), b >> 4, wheel, 0};
    if (other_addr)
        report_mouse(data, sizeof(data));
}

static IocFrame reply;

static uint8_t *service(unsigned len, uint8_t mask, uint8_t cap, uint8_t take, uint8_t status)
{
    IocFrame request = {{0x13, 0x39, 0, len, mask, cap, take}};
    handler_hid_service(&request, &reply);
    assert(reply.bytes[0] == 0x93 && reply.bytes[1] == 0x39 && reply.bytes[2] == status);
    if (status)
        assert(reply.bytes[3] == 0);
    return reply.bytes + 4;
}

static void arm(uint8_t mask)
{
    assert(*service(1, mask, 0, 0, 0) == mask && reply.bytes[3] == 1);
}

static void expect(const uint8_t *data, unsigned size)
{
    assert(reply.bytes[3] == size && !memcmp(data, reply.bytes + 4, size));
}

#define EXPECT(...) expect((uint8_t[]){__VA_ARGS__}, sizeof((uint8_t[]){__VA_ARGS__}))
#define RING (CTSB_LAT == CTSB_ASSERTED)

int main(void)
{
    unsigned i;
    uint8_t *d;
    assert(IOC_FW_LEVEL >= 77 && CMD_HID_SERVICE == 0x13 && is_command_class(0x13));
    reset();
    service(3, 3, 0, 1, 0);
    EXPECT(0,0,0,0,0,0,0,0,0,0,0,0,0);
    other_addr = 1;
    report(0,0,0,0);
    assert(!RING);
    uint8_t unknown[] = {1,1,1,1,1,1,1};
    report_mouse(unknown,7);
    report_mouse(unknown,6);
    assert(!RING);
    reset();
    other_addr = 1;
    report(0,4,-1,0);
    report(0,-4,1,0);
    assert(!RING);
    arm(3);
    assert(RING);
    service(0,0,0,0,1);
    service(1,4,0,0,1);
    service(2,0,0,0,1);
    service(3,0,17,0,1);
    service(3,0,14,1,1);
    service(3,0,0,2,1);
    service(3,8,0,1,1);
    service(4,0,0,0,1);
    assert(RING);
    service(3,3,0,0,0);
    EXPECT(2,0,0);
    report(1,0,0,0);
    report(0,0,0,0);
    report(1,0,0,0);
    assert(!RING);
    input_put_byte('a');
    input_put_byte('b');
    assert(RING);
    service(3,3,1,0,0);
    EXPECT(3,1,0,'a');
    assert(!RING);
    service(3,3,1,0,0);
    EXPECT(2,0,0,'b');
    service(3,3,0,1,0);
    EXPECT(0,0,0,3,1,1,0,0,0,0,0,0,1);
    report(1,0,0,0);
    assert(!RING);
    report(0,0,0,0);
    assert(RING);
    service(3,3,0,1,0);
    EXPECT(0,0,0,3,0,0,0,0,0,0,0,0,1);
    report(0,0,0,0);
    assert(!RING);
    report(0,0,0,-1);
    assert(RING);
    arm(0);
    input_put_byte('a');
    input_put_byte('b');
    assert(!RING);
    arm(2);
    assert(RING);
    service(3,2,0,1,0);
    EXPECT(1,2,0,3,0,0,0,0,0,0,255,255,0);
    assert(!RING);
    arm(1);
    assert(RING);
    service(3,3,16,0,0);
    EXPECT(0,0,0,'a','b');
    report(2,7,-8,0);
    unplug();
    assert(RING);
    service(3,3,0,1,0);
    EXPECT(0,0,0,0,0,2,7,0,248,255,0,0,2);
    other_addr = 1;
    report(0,0,0,0);
    assert(!RING);
    for (i=0; i<16; ++i) input_put_byte('x');
    report(0,1,0,0);
    d = service(3,3,13,1,0);
    assert(reply.bytes[3] == 26 && d[0] == 1 && d[1] == 3 && d[6] == 1 && !RING);
    for (i=13; i<26; ++i) assert(d[i] == 'x');
    for (i=0; i<300; ++i) report(0,2047,-2048,-128);
    assert(RING);
    service(3,3,16,0,0);
    EXPECT(2,0,0,'x','x','x');
    service(3,3,0,1,0);
    EXPECT(0,0,0,3,0,0,255,127,1,128,1,128,0);
    report(1,1,0,0);
    assert(RING);
    reset();
    assert(!RING);
    other_addr = 1;
    report(0,1,0,0);
    assert(!RING);
    input_put_byte('a');
    input_put_byte('b');
    assert(RING);
    service(3,3,0,0,0);
    EXPECT(3,2,0);
    puts("test_hid_service: PASS (production report, queue, reset, mask, release and command paths)");
    return 0;
}
