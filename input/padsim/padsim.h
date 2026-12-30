// Lab only. Plays simulated game controllers through uhid and uinput
// descriptors that the loader opened before it dropped privileges.
#ifndef PADSIM_H
#define PADSIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SLOTS 4
#define REPORT_MAX 80

// One name per physical button across all families. A device's tables say
// which of them exist on it.
enum button {
    B_SOUTH, B_EAST, B_WEST, B_NORTH, B_L1, B_R1, B_L2, B_R2,
    B_SELECT, B_START, B_L3, B_R3, B_SYS, B_PAD, B_PAD2,
    B_SHARE, B_MUTE, B_FN1, B_FN2, B_PADDLE_L, B_PADDLE_R,
    B_GRIP_L, B_GRIP_R, B_GRIP_L2, B_GRIP_R2, B_QAM,
    B_COUNT
};
extern const char *const button_names[B_COUNT];

enum { DPAD_UP = 1, DPAD_RIGHT = 2, DPAD_DOWN = 4, DPAD_LEFT = 8 };

struct contact {
    bool down;
    uint8_t id;
    uint16_t x, y; // 0..65535 across the surface, origin top left
};

// Device-independent state. The timeline produces it, the tables scale it.
struct pad_state {
    int16_t lx, ly, rx, ry; // -32767..32767, right and down positive
    uint16_t lt, rt;        // 0..32767
    uint8_t dpad;
    uint32_t buttons;       // 1 << enum button
    struct contact touch[2];
    int32_t gyro[3];        // millidegrees per second: pitch, yaw, roll
    int32_t accel[3];       // milli-g: x, y (up at rest), z
    uint64_t us;            // timeline time
    uint32_t seq;           // reports sent since the connect
};

// A field of a report: `width` bits, little-endian, starting at `bit` of
// `byte`. Offsets count from the report id byte.
enum control {
    C_CONST, C_LX, C_LY, C_RX, C_RY, C_LT, C_RT, C_HAT, C_COUNTER, C_STAMP,
    C_GX, C_GY, C_GZ, C_AX, C_AY, C_AZ, C_TSTAMP,
    C_T0_ID, C_T0_UP, C_T0_X, C_T0_Y, C_T1_ID, C_T1_UP, C_T1_X, C_T1_Y,
    C_BTN // C_BTN + enum button
};
struct field {
    uint8_t control, byte, bit, width, value;
};

enum hat { HAT_NONE, HAT_0_7, HAT_1_8 };

struct layout {
    const char *name;
    uint8_t id, size;   // size counts the id byte
    uint8_t crc_seed;   // 0: no checksum. Else CRC-32 of seed + report in the last four bytes
    uint8_t hat;
    uint16_t touch_w, touch_h;
    uint16_t gyro_per_dps, accel_per_g;
    uint8_t stamp_num, stamp_den; // sensor clock ticks per microsecond
    const struct field *fields;
    uint8_t count;
};

struct feature {
    uint8_t id, size;
    uint8_t crc_seed;
    uint8_t address_at; // 0: none. Else six address bytes, last octet first
    const uint8_t *data;
    uint8_t data_size;
};

// Named bytes of an output report, for the log only.
struct outfield {
    const char *name;
    uint8_t byte, size;
};
struct output {
    uint8_t id, crc_seed;
    const struct outfield *fields;
    uint8_t count;
};

// A d-pad made of keys is four more bits above the buttons.
enum { K_DPAD_UP = B_COUNT, K_DPAD_RIGHT, K_DPAD_DOWN, K_DPAD_LEFT };
struct evkey {
    uint8_t button;
    uint16_t code;
};
enum evsource {
    E_LX, E_LY, E_RX, E_RY, E_LT, E_RT, E_HAT_X, E_HAT_Y,
    E_PAD0_X, E_PAD0_Y, E_PAD1_X, E_PAD1_Y, E_GX, E_GY, E_GZ, E_AX, E_AY, E_AZ
};
struct evabs {
    uint8_t source;
    uint16_t code;
    int32_t min, max, fuzz, flat;
};
struct evnode {
    const char *suffix; // appended to the device name
    bool sensors;       // INPUT_PROP_ACCELEROMETER and MSC_TIMESTAMP
    const struct evkey *keys;
    uint8_t key_count;
    const struct evabs *abs;
    uint8_t abs_count;
};

enum route { ROUTE_UHID, ROUTE_UINPUT };

struct device {
    const char *name;    // as written in pad-mode
    const char *product; // the real device's name
    uint8_t route;
    uint16_t bus, vendor, product_id, version;
    uint16_t trigger_click; // analog value from which the digital trigger bit is set
    // uhid
    const char *descriptor;       // name of the report descriptor
    const struct layout *basic;   // sent from the connect
    const struct layout *full;    // sent after a feature request named in `wake` was answered
    uint8_t wake[2];
    const struct layout *system;  // separate report that carries only the system button
    const struct feature *features;
    uint8_t feature_count;
    const struct output *outputs;
    uint8_t output_count;
    // uinput
    const struct evnode *nodes;
    uint8_t node_count;
    uint16_t gyro_per_dps, accel_per_g;
};

extern const struct device devices[];
extern const unsigned device_count;
const struct device *find_device(const char *name);

struct rdesc {
    const char *name;
    const uint8_t *data;
    uint16_t size;
    uint16_t vendor, product;
};
const struct rdesc *find_rdesc(const char *name);

// pack.c
uint32_t crc32_seeded(uint8_t seed, const uint8_t *data, size_t size);
void put_bits(uint8_t *report, unsigned byte, unsigned bit, unsigned width, uint32_t value);
uint32_t get_bits(const uint8_t *report, unsigned byte, unsigned bit, unsigned width);
const struct field *find_field(const struct layout *layout, unsigned control);
uint32_t field_value(const struct layout *layout, const struct field *field,
                     const struct pad_state *state);
void pack_report(const struct layout *layout, const struct pad_state *state, uint8_t *report);
size_t pack_feature(const struct feature *feature, unsigned slot, uint8_t *out);
void slot_address(unsigned slot, uint8_t address[6]);
int32_t ev_value(const struct device *device, const struct evabs *abs,
                 const struct pad_state *state);

// timeline.c
enum timeline { TL_FULL, TL_AXES, TL_HOLD, TL_REPLUG, TL_LOOP, TL_COUNT };
extern const char *const timeline_names[TL_COUNT];
enum phase {
    PH_OFF, PH_IDLE, PH_GESTURE, PH_STICK_L, PH_STICK_R, PH_DPAD, PH_TRIGGER_L,
    PH_TRIGGER_R, PH_BUTTONS, PH_TOUCH1, PH_TOUCH2, PH_YAW, PH_PITCH, PH_ROLL,
    PH_COUNT
};
extern const char *const phase_names[PH_COUNT];
enum { OPT_SYS = 1, OPT_CLICK = 2, OPT_REALNAME = 4 };
struct moment {
    enum phase phase;
    int press; // enum button held by the buttons phase, or -1
    struct pad_state state;
};
int16_t sine(uint32_t turn16);
unsigned button_order(const struct device *device, unsigned options, uint8_t order[16]);
void timeline_at(enum timeline timeline, const struct device *device, unsigned options,
                 uint64_t us, struct moment *out);
uint64_t timeline_length(enum timeline timeline);

// mode.c
struct pad_request {
    const struct device *device;
    enum timeline timeline;
    unsigned options;
    unsigned hz;
};
struct pad_mode {
    unsigned count; // 0: off
    struct pad_request pads[SLOTS];
};
// Returns NULL, or the reason the line was refused.
const char *parse_mode(const char *line, size_t size, struct pad_mode *mode);

// The two ways out: the inherited descriptors, or text on stdout.
struct out {
    bool dump;
    bool test; // descriptors are a test harness: ioctls are skipped
    int64_t ms;
};
extern struct out out;
int out_write(unsigned slot, const char *channel, int fd, const void *data, size_t size);
int out_ioctl(unsigned slot, const char *channel, int fd, unsigned long request,
              const char *name, unsigned long value, const char *text);
void log_line(int slot, const char *device, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

// uhid.c
struct uhid_event;
int uhid_create(unsigned slot, int fd, const struct device *device, bool realname);
int uhid_destroy(unsigned slot, int fd);
int uhid_input(unsigned slot, int fd, const uint8_t *report, size_t size);
// Returns the feature id that was requested, or -1.
int uhid_handle(unsigned slot, int fd, const struct device *device,
                const struct uhid_event *event, size_t size);

// uinput.c
struct evstate {
    int32_t last[2][64];
    uint32_t keys;
};
int uinput_create(unsigned slot, const int *fds, const struct device *device, bool realname,
                  struct evstate *ev);
int uinput_destroy(unsigned slot, const int *fds, const struct device *device);
int uinput_send(unsigned slot, const int *fds, const struct device *device,
                const struct pad_state *state, struct evstate *ev);

#endif
