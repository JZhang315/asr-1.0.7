/* battery: a simple lithium cell (voltage curve + inner resistance) and the board as load; the charger chip works alone */
#include "t.h"
#include "battery.h"
#include "b7_config.h"
static battery_t B; static int empties; static float soc, cap, rin, vbat;
static void o_empty(void) { empties++; }
static float ocv(float s) { static const float v[] = {2500, 3300, 3480, 3580, 3640, 3690, 3750, 3830, 3920, 4040, 4200}; if (s <= 0) return 2500 + 20000 * s; if (s >= 1) return 4200; int i = (int)(s * 10); return v[i] + (v[i + 1] - v[i]) * (s * 10 - i); }
static void cell(float s, float c, float r) { soc = s; cap = c; rin = r; empties = 0; bat_init(&B, o_empty); }
static void sim(long sec, bool usb, float load) { for (long t = 0; t < sec; t++) { float i = usb ? 0 : load; vbat = ocv(soc) - i * rin; soc -= i / cap / 3600; bat_tick(&B, (uint32_t)vbat, usb); } }
int main(void)
{
    cell(.5f, 800, .15f); sim(5, 0, 60); CHECK(bat_can_start(&B) && !B.low, "half full, no USB -> runs");
    { long h = 0; while (!empties && h < 900) { sim(360, 0, 60); h++; } CHECK(empties == 1 && vbat > 3150 && vbat < 3320, "empty -> switches off once at %.0f mV", vbat); }
    cell(.115f, 800, .15f); sim(20, 0, 25); CHECK(B.low && !empties, "low warning at %.0f mV", B.mv * 1.0);
    cell(.16f, 800, .5f); { float lowest = 9999; sim(60, 0, 25); for (int k = 0; k < 30; k++) { sim(2, 0, 300); if (vbat < lowest) lowest = vbat; sim(8, 0, 40); } CHECK(!empties && lowest < BAT_EMPTY_MV, "old cell, short dips to %.0f mV do not switch the board off", lowest); }
    cell(.03f, 800, .2f); sim(5, 0, 5); CHECK(!bat_can_start(&B), "empty and no USB -> does not start"); sim(10, 0, 5); CHECK(empties == 1, "      switches off"); sim(5, 1, 5); CHECK(bat_can_start(&B) && !B.off && !B.low, "      USB plugged in -> starts");
    cell(.5f, 800, .1f); CHECK(!bat_can_start(&B), "no measurement yet -> waits"); int last = 5, up = 0; for (float s = 1; s > 0; s -= .02f) { cell(s, 1e9f, 0); sim(3, 0, 1); int l = bat_level(&B); if (l > last) up++; last = l; } CHECK(!up && last == 0, "battery bars go down from 5 to 0");
    END("battery");
}
