const paths = {
  light:
    "M9 18h6m-5 3h4 M9 15.5c0-1.8-3-3.2-3-7a6 6 0 0 1 12 0c0 3.8-3 5.2-3 7z",
  sensor: "M2 12h4l3-7 5 14 3-7h5",
  fan: "M12 10c-2-7-8-6-7-2 .4 2 3 3 5 4 M14 12c7-2 6-8 2-7-2 .4-3 3-4 5 M12 14c2 7 8 6 7 2-.4-2-3-3-5-4 M10 12c-7 2-6 8-2 7 2-.4 3-3 4-5 M14 12a2 2 0 1 1-4 0 2 2 0 0 1 4 0",
  rvc: "M21 13a9 7 0 1 1-18 0 9 7 0 1 1 18 0z M5 15c4 3 10 3 14 0 M12 9h2",
  thermostat: "M9 14V5a3 3 0 0 1 6 0v9a5 5 0 1 1-6 0z M12 8v9",
  rule: "M7 7v9a2 2 0 0 0 2 2h6 M7 11h4a5 5 0 0 0 5-5 M9 4a2 2 0 1 1-4 0 2 2 0 0 1 4 0 M18 4a2 2 0 1 1-4 0 2 2 0 0 1 4 0 M19 18a2 2 0 1 1-4 0 2 2 0 0 1 4 0",
  trash: "M4 7h16 M9 7V4h6v3 M6.5 7l1 14h9l1-14 M10 10v7 M14 10v7",
  right: "m9 6 6 6-6 6",
  back: "m10 5-7 7 7 7 M3 12h17",
  device: "M5 4h14v14H5z M9 21h6",
};
export function Glyph(p) {
  return (
    <svg
      aria-hidden="true"
      viewBox="0 0 24 24"
      fill="none"
      stroke="currentColor"
      stroke-width="1.65"
      stroke-linecap="round"
      stroke-linejoin="round"
    >
      <path d={paths[p.name] || paths.device} />
    </svg>
  );
}
