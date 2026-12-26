// Where regions are drawn on the map. Their names say nothing certain, so places.json has the last word;
// it is read when the page opens and can be changed without building the page again.
import { NORTH, SOUTH } from "./land.ts";

export type Place = [latitude: number, longitude: number];
export interface Places {
  coordinator: Place | null;
  regions: Record<string, Place>;
}

export const WIDTH = 360;
const STRETCH = 1.25; // true to scale at 37 degrees, where most players live, instead of at the equator
export const HEIGHT = (NORTH - SOUTH) * STRETCH;

export function onMap([latitude, longitude]: Place): { x: number; y: number } {
  return { x: longitude + 180, y: (NORTH - latitude) * STRETCH };
}

/** "eu-west-2" is looked up as it is, then as "eu-west", then as "eu". */
export function placeOf(region: string, places: Places): Place | null {
  for (let name = region.toLowerCase(); name !== ""; name = name.slice(0, Math.max(0, name.lastIndexOf("-")))) {
    const place = places.regions[name];
    if (place) return place;
  }
  return null;
}

export type Side = "right" | "left" | "top" | "bottom";

/** On which side of its dot each label has room, given sizes in pixels. The first ones choose first. */
export function layLabels(dots: { x: number; y: number; w: number; h: number; gap?: number }[], size: { width: number; height: number }): Side[] {
  const taken: { l: number; r: number; t: number; b: number }[] = dots.map(({ x, y, gap = 16 }) => ({ l: x - gap + 4, r: x + gap - 4, t: y - gap + 4, b: y + gap - 4 }));
  return dots.map((d, i) => {
    const { h, gap = 16 } = d;
    const boxes: Record<Side, { l: number; r: number; t: number; b: number }> = {
      right: { l: d.x + gap, r: d.x + gap + d.w, t: d.y - h / 2, b: d.y + h / 2 },
      left: { l: d.x - gap - d.w, r: d.x - gap, t: d.y - h / 2, b: d.y + h / 2 },
      top: { l: d.x - d.w / 2, r: d.x + d.w / 2, t: d.y - gap - h, b: d.y - gap },
      bottom: { l: d.x - d.w / 2, r: d.x + d.w / 2, t: d.y + gap, b: d.y + gap + h },
    };
    const fitting = (["right", "left", "top", "bottom"] as Side[]).filter((side) => {
      const b = boxes[side];
      return b.l >= 0 && b.r <= size.width && b.t >= 0 && b.b <= size.height;
    });
    const isFree = (side: Side) => taken.every((o, k) => k === i || boxes[side].r <= o.l || boxes[side].l >= o.r || boxes[side].b <= o.t || boxes[side].t >= o.b);
    // Better on top of another label than out of the picture.
    const side = fitting.find(isFree) ?? fitting[0] ?? (d.x > size.width / 2 ? "left" : "right");
    taken.push(boxes[side]);
    return side;
  });
}
