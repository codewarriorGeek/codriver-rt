# Parking data

`ohio_turnpike.csv`: the 14 Ohio Turnpike service plazas (one per direction at seven
mileposts), with truck parking capacity, for `brain`'s parking tool.

- **Source:** the Ohio Turnpike and Infrastructure Commission's own pages, read on
  2026-12-04: each plaza's trucker page (linked per row) and the overnight parking page
  (https://www.ohioturnpike.org/truckers/service-plazas/truckers-lounge/overnight-parking).
  The two agree on every truck space count.
- **What is here:** facts only (name, direction, milepost, space count, diesel, showers,
  24-hour food), in our own table with a link to the source of each row. No text, images
  or other material from the site is copied. The Commission's terms of use limit
  republishing its material; plain facts like these are generally not protected, but
  ask the Commission before any commercial use.
- **Not real-time:** the counts are capacity. The assistant says so ("how many are free
  right now is not known").
- **Diesel** is stated for the Turnpike's plazas as a group (fuel price page), not plaza
  by plaza.
- Coordinates were left out on purpose: the milepost is enough for a trip along the
  Turnpike, and position comes from the odometer (see `data/routes/`).
