#include "gamepad.h"

#include <math.h>
#include <string.h>

static int16_t unpack(const uint8_t *p) {
    return (int16_t)(p[0] | (uint16_t)p[1] << 8);
}

static float norm2(const float v[3]) {
    return v[0]*v[0] + v[1]*v[1] + v[2]*v[2];
}

// Integrate body-frame angular velocity and correct tilt using gravity.
// No magnetometer or position measurement. Recenter manually to reset yaw.
static void update(struct attitude *s, enum model model, uint32_t ticks, struct gamepad *g) {
    float omega[3], a[3];
    for (int i = 0; i < 3; ++i) {
        omega[i] = g->gyro[i] * (3.14159265f / (16 * 180));
        a[i] = g->accel[i] / 8192.0f;
    }
    // Sony sensor clocks are 187.5 kHz (DS4) and 3 MHz (DualSense).
    // Use unsigned subtraction for wraparound, not Bluetooth arrival times.
    uint32_t delta = ticks - s->ticks;
    float dt = model == DS4 ? (uint16_t)delta / 187500.0f : delta / 3000000.0f;
    bool held = (g->buttons & (1u << TOUCH)) != 0;
    if (!s->initialized || (held && !s->held)) {
        *s = (struct attitude){.q = {0, 0, 0, 1}, .initialized = true};
        dt = 0;
    }
    s->held = held;
    s->ticks = ticks;
    if (dt > 0.05f) {
        // A sensor discontinuity breaks evidence of sustained rest.
        s->stationary = s->rest_energy = 0;
        dt = 0;
    }

    float *q = s->q;
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float m = sqrtf(norm2(a));
    bool gravity = m > 0.88f && m < 1.12f;
    // Brief stillness at startup or after recentering estimates gyro bias.
    if (gravity && dt > 0 && s->calibration_time < 0.6f && norm2(omega) < 0.0012f) {
        s->calibration_time += dt;
        for (int i = 0; i < 3; ++i)
            s->bias[i] += (omega[i] - s->bias[i]) * dt / s->calibration_time;
    }
    for (int i = 0; i < 3; ++i) omega[i] -= s->bias[i];
    // A single noisy sample can keep resetting the stillness timer
    // when the residual bias is only a few gyro counts. Use 120 ms of
    // smoothed energy for calibration only. Aiming always uses raw rates.
    if (gravity && dt > 0 && s->calibration_time >= 0.6f) {
        float speed2 = norm2(omega);
        s->rest_energy += (speed2 - s->rest_energy) * dt / (0.12f + dt);
        // Require about 0.33 deg/s RMS and veto excursions above 0.57 deg/s.
        if (s->rest_energy < 0.000033f && speed2 < 0.0001f) {
            s->stationary += dt;
            if (s->stationary > 0.75f) {
                float blend = dt / (1.5f + dt);
                for (int i = 0; i < 3; ++i) s->bias[i] += blend * omega[i];
            }
        } else {
            s->stationary = 0;
        }
    } else if (dt > 0 || !gravity) {
        s->stationary = s->rest_energy = 0;
    }
    if (gravity) {
        for (int i = 0; i < 3; ++i) a[i] /= m;
        // Transform initial up into today's controller frame via inverse(q).
        float *u = s->up;
        if (norm2(u) == 0) memcpy(u, a, sizeof s->up);
        float ux = (1-2*(y*y+z*z))*u[0] + 2*(x*y+z*w)*u[1] + 2*(x*z-y*w)*u[2];
        float uy = 2*(x*y-z*w)*u[0] + (1-2*(x*x+z*z))*u[1] + 2*(y*z+x*w)*u[2];
        float uz = 2*(x*z+y*w)*u[0] + 2*(y*z-x*w)*u[1] + (1-2*(x*x+y*y))*u[2];
        omega[0] += 1.5f * (a[1]*uz - a[2]*uy);
        omega[1] += 1.5f * (a[2]*ux - a[0]*uz);
        omega[2] += 1.5f * (a[0]*uy - a[1]*ux);
    }
    float dx = omega[0] * dt/2, dy = omega[1] * dt/2, dz = omega[2] * dt/2;
    q[0] += w*dx + y*dz - z*dy;
    q[1] += w*dy + z*dx - x*dz;
    q[2] += w*dz + x*dy - y*dx;
    q[3] -= x*dx + y*dy + z*dz;
    float scale = 1.0f / sqrtf(norm2(q) + q[3]*q[3]);
    for (int i = 0; i < 4; ++i) {
        q[i] *= scale;
        g->axis[QX+i] = (int)lroundf(q[i] * 32767);
    }
}

static bool controls(const uint8_t *base, const uint8_t *buttons, const uint8_t *triggers,
                     bool mute, struct gamepad *g) {
    unsigned hat = buttons[0] & 15;
    static const int hat_x[] = {0, 1, 1, 1, 0, -1, -1, -1, 0};
    static const int hat_y[] = {-1, -1, 0, 1, 1, 1, 0, -1, 0};
    if (hat > 8) return false;
    g->buttons = (buttons[0] >> 4) | (buttons[1] << 4)
               | ((buttons[2] & (mute ? 7 : 3)) << 12);
    // Both 127 and 128 map to zero. The reported extrema are symmetric.
    for (int i = 0; i < 4; ++i) g->axis[i] = base[i] - (base[i] < 128 ? 127 : 128);
    g->axis[TRIGGER_L] = triggers[0];
    g->axis[TRIGGER_R] = triggers[1];
    g->axis[HAT_X] = hat_x[hat];
    g->axis[HAT_Y] = hat_y[hat];
    return true;
}

bool read_simple(enum model model, const uint8_t *packet, size_t size, struct gamepad *g) {
    if ((model != DS4 && model != DUALSENSE) || size != 10 || packet[0] != 1) return false;
    *g = (struct gamepad){0};
    return controls(packet + 1, packet + 5, packet + 8, false, g);
}

bool launcher_edge(struct ps_button *state, unsigned buttons) {
    // A pad may still have PS held from waking. Require an observed release.
    bool down = (buttons & (1u << PS)) != 0;
    bool edge = down && state->released;
    state->released = !down;
    return edge;
}

bool read_gamepad(enum model model, bool bluetooth, const uint8_t *packet, size_t size,
                  struct attitude *s, struct gamepad *g) {
    struct sample touch;
    if (!decode(model, bluetooth, packet, size, &touch)) return false;
    const uint8_t *base = packet + (bluetooth ? (model == DS4 ? 3 : 2) : 1);
    const uint8_t *buttons = base + (model == DS4 ? 4 : 7);
    const uint8_t *triggers = base + (model == DS4 ? 7 : 4);
    const uint8_t *gyro = base + (model == DS4 ? 12 : 15);
    const uint8_t *time = base + (model == DS4 ? 9 : 27);
    if (!controls(base, buttons, triggers, model == DUALSENSE, g)) return false;
    for (int i = 0; i < 3; ++i) {
        g->gyro[i] = unpack(gyro + 2*i);
        g->accel[i] = unpack(gyro + 6 + 2*i);
    }
    uint32_t ticks = (uint16_t)unpack(time);
    if (model == DUALSENSE) ticks |= (uint32_t)(uint16_t)unpack(time + 2) << 16;
    update(s, model, ticks, g);
    return true;
}

// Match the precise HID sysfs node and a direct input child, never a second
// controller of the same model or a sibling USB interface.
bool input_sibling(const char *hid, const char *input) {
    size_t n = strlen(hid);
    if (!n || strncmp(input, hid, n) || strncmp(input + n, "/input/input", 12)) return false;
    const char *index = input + n + 12;
    return *index && strspn(index, "0123456789") == strlen(index);
}

bool gamepad_registered(FILE *dump, const char *name) {
    char line[1024];
    bool ours = false;
    unsigned found = 0;
    while (fgets(line, sizeof line, dump)) {
        char *s = line + strspn(line, " \t");
        s[strcspn(s, "\r\n")] = 0;
        if (!strncmp(s, "Device ", 7)) {
            const char *colon = strstr(s, ": ");
            ours = colon && !strcmp(colon + 2, name);
        }
        unsigned sources;
        // InputDevice.SOURCE_GAMEPAD | InputDevice.SOURCE_JOYSTICK
        if (ours && sscanf(s, "Sources: 0x%x", &sources) == 1 &&
            (sources & 0x01000411u) == 0x01000411u) ++found;
    }
    return found == 1 && !ferror(dump);
}
