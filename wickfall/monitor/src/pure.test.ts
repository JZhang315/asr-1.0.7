import assert from "node:assert/strict";
import { test } from "node:test";
import type { Server, Status } from "./api.ts";
import { ago, count, duration, memory, ms, percent } from "./format.ts";
import { busiest, capacityUsed, change, protection, worst } from "./health.ts";
import { LAND, NORTH, SOUTH, STEP } from "./land.ts";
import { HEIGHT, layLabels, onMap, placeOf, WIDTH, type Places } from "./places.ts";
import { lastKnown, runs, ticks, timeTicks } from "./scale.ts";

test("numbers are short and honest", () => {
  assert.deepEqual([0, 7, 1284, 9999, 12_900, 240_000, 4_200_000].map(count), ["0", "7", "1,284", "9,999", "12.9K", "240K", "4.2M"]);
  assert.deepEqual([0, 0.004, 0.126, 1].map(percent), ["0%", "<1%", "13%", "100%"]);
  assert.deepEqual([0.04, 2.34, 48, 1500].map(ms), ["0.04 ms", "2.3 ms", "48 ms", "1.5 s"]);
  assert.deepEqual([34.2, 2048].map(memory), ["34 MB", "2 GB"]);
  assert.deepEqual([5, 125, 900, 3700, 90_000].map(duration), ["5 s", "2 min 5 s", "15 min", "1 h 1 min", "1 d 1 h"]);
});

test("axes end at a round number that is high enough", () => {
  for (const max of [0.03, 0.7, 1, 3, 7, 12, 99, 100, 101, 1234, 80_000]) {
    const t = ticks(max);
    assert.equal(t[0], 0);
    assert.ok(t.at(-1)! >= max * 0.999 && t.length >= 2 && t.length <= 6, `${max}: ${t}`);
  }
  assert.deepEqual(ticks(3, 4, true), [0, 1, 2, 3]);
  assert.deepEqual(ticks(0, 4, true), [0, 1]);
});

test("time labels fall on full minutes within the range", () => {
  const end = Date.UTC(2026, 11, 25, 12, 3, 20);
  for (const span of [900_000, 3_600_000, 86_400_000]) {
    const t = timeTicks(end - span, end);
    assert.ok(t.length >= 2 && t.length <= 6, `${span}: ${t.length}`);
    assert.ok(t.every((at) => at >= end - span && at <= end && at % 60_000 === 0));
  }
});

test("lines stop where nothing is known", () => {
  assert.deepEqual(runs([null, 1, 2, null, null, 3]), [[1, 2], [5, 5]]);
  assert.deepEqual(runs([null, null]), []);
  assert.equal(lastKnown([1, 0, null]), 0);
  assert.equal(lastKnown([null]), null);
});

test("times and small numbers read well", () => {
  assert.deepEqual([5, 130, 7300, 200_000].map(ago), ["just now", "2 min ago", "2 h ago", "2 d ago"]);
  assert.equal(ms(0), "0 ms");
  assert.deepEqual([memory(0.05, true), memory(3, true), memory(0.05)], ["51 KB", "3 MB", "0 MB"]);
});

test("protection says what is missing, and nothing is fine by default", () => {
  const now = 1_800_000_000, day = 86_400;
  const c = { encryption: "required", login: "steam", certificate_until: now + 60 * day, backup_at: now - 3600 } as Status["coordinator"];
  const states = (change: Partial<Status["coordinator"]>) => protection({ ...c, ...change }, now, String).map((x) => x.state);
  assert.deepEqual(states({}), ["good", "good", "good", "good"]);
  assert.deepEqual(states({ encryption: "off", certificate_until: null, login: "dev", backup_at: 0 }), ["warning", "warning", "warning"]);
  assert.deepEqual(states({ encryption: "optional" }), ["warning", "good", "good", "good"]);
  assert.deepEqual([13, 2, -1].map((d) => states({ certificate_until: now + d * day })[2]), ["warning", "critical", "critical"]);
  assert.equal(states({ backup_at: now - 2 * day })[3], "warning");
  assert.equal(worst([]), "good");
  assert.equal(worst([{ level: "warning", text: "" }, { level: "critical", text: "" }]), "critical");
});

test("lost servers count neither as room nor as busy", () => {
  const server = (server: string, state: string, matches: number, capacity: number, network: number, workers: number) => ({ server, state, matches, capacity, network, workers }) as Server;
  const all = [server("a", "up", 5, 10, 0.2, 0.3), server("b", "up", 0, 30, 0.1, 0.6), server("c", "lost", 9, 10, 1, 1)];
  assert.equal(capacityUsed(all), 5 / 40);
  assert.equal(busiest(all)!.server, "b");
  assert.equal(capacityUsed([]), 0);
  assert.equal(busiest([all[2]!]), null);
});

test("a trend needs something to compare with", () => {
  assert.deepEqual(change([null, 4, 5, null, 9, null]), { by: 5, from: 1 });
  assert.equal(change([null, null, 4, 5]), null);
  assert.equal(change([]), null);
});

test("regions are found by the beginning of their name", () => {
  const places: Places = { coordinator: null, regions: { eu: [50, 9], "eu-west": [53, -6] } };
  assert.deepEqual(placeOf("EU-West-2", places), [53, -6]);
  assert.deepEqual(placeOf("eu-3", places), [50, 9]);
  assert.equal(placeOf("europe", places), null);
  assert.equal(placeOf("local", places), null);
});

test("the map has land where there is land", () => {
  assert.equal(LAND.length, (NORTH - SOUTH) / STEP);
  assert.ok(LAND.every((row) => row.length === 360 / STEP / 4));
  const isLand = (latitude: number, longitude: number) => {
    const column = Math.floor((longitude + 180) / STEP);
    return (parseInt(LAND[Math.floor((NORTH - latitude) / STEP)]![column >> 2]!, 16) & (8 >> (column & 3))) !== 0;
  };
  for (const [lat, lon] of [[49, 9], [39, -98], [-25, 134], [-10, -55], [55, 90], [10, 20]] as const) assert.ok(isLand(lat, lon), `${lat}, ${lon}`);
  for (const [lat, lon] of [[30, -40], [0, -150], [-30, 80], [56, 3], [-40, 0]] as const) assert.ok(!isLand(lat, lon), `${lat}, ${lon}`);
  const middle = onMap([(NORTH + SOUTH) / 2, 0]);
  assert.deepEqual([middle.x, middle.y], [WIDTH / 2, HEIGHT / 2]);
});

test("labels stay in the picture and off each other where they can", () => {
  const size = { width: 400, height: 200 };
  const dot = (x: number, y: number) => ({ x, y, w: 80, h: 34 });
  assert.deepEqual(layLabels([dot(100, 100)], size), ["right"]);
  assert.deepEqual(layLabels([dot(380, 100)], size), ["left"]);
  assert.deepEqual(layLabels([dot(100, 100), dot(150, 100)], size)[0], "left"); // to the right there is the other dot
  assert.equal(new Set(layLabels([dot(200, 100), dot(200, 104)], size)).size, 2);
});
