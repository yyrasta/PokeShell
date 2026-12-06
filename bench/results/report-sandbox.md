*Host: Intel(R) Xeon(R) Processor @ 2.10GHz · 2 vCPU · 8023 MB · kernel 6.18.44-fc-v1252 · sway version 1.9*

| scenario | n | PSS MB | RSS MB | private MB | startup ms | threads | idle CPU % | wakeups/s | fps |
|---|--:|---|--:|--:|--:|--:|---|--:|--:|
| `cairo/bar@1` | 3 | 8.7 [8.7–8.8] | 14.6 | 4.3 | 23 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/island@1` | 3 | 8.7 [8.7–8.8] | 14.6 | 4.3 | 24 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/panel@1` | 3 | 10.7 [10.6–10.7] | 17.0 | 5.7 | 20 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/full@1` | 3 | 10.7 [10.7–10.8] | 18.6 | 4.3 | 25 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/bar+8fps@1` | 3 | 8.9 [8.8–8.9] | 15.0 | 4.2 | 22 | 2 | 0.23 [0.23–0.26] | 16.0 | 8.0 |
| `cairo/panel+60fps@1` | 3 | 11.1 [11.1–11.1] | 17.9 | 5.6 | 20 | 2 | 3.25 [3.02–3.38] | 122.2 | 61.1 |
| `cairo/full+8fps@1` | 3 | 14.6 [14.6–14.7] | 22.5 | 8.2 | 22 | 2 | 0.26 [0.26–0.28] | 16.0 | 8.0 |
| `cairo/full+8fps[no-damage]@1` | 3 | 12.7 [12.7–12.8] | 22.5 | 4.3 | 20 | 2 | 1.28 [1.20–1.28] | 16.0 | 8.0 |
| `cairo/bar[toytext]@1` | 3 | 7.6 [7.5–7.6] | 12.6 | 3.9 | 22 | 1 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `gtk4/bar@1` | 3 | 20.7 [20.4–20.9] | 27.1 | 15.9 | 32 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `gtk4/panel@1` | 3 | 22.3 [22.3–22.4] | 29.2 | 17.0 | 54 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `gtk4/full@1` | 3 | 22.7 [22.6–22.8] | 30.9 | 16.0 | 34 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `gtk4/bar+8fps@1` | 3 | 20.9 [20.8–21.0] | 27.4 | 16.0 | 30 | 5 | 0.40 [0.38–0.41] | 16.0 | 8.0 |
| `gtk4/panel+60fps@1` | 3 | 178.6 [178.5–179.3] | 339.9 | 18.7 | 52 | 5 | 16.34 [15.40–17.23] | 122.1 | 61.0 |
| `gtk4/island@1` | 3 | 20.7 [20.7–20.7] | 27.0 | 15.9 | 32 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `qt/bar@1` | 3 | 39.9 [39.9–40.2] | 45.5 | 35.9 | 38 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `qt/island@1` | 3 | 39.8 [39.8–39.9] | 45.4 | 35.8 | 51 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `qt/panel@1` | 3 | 41.6 [41.6–41.8] | 47.6 | 37.2 | 47 | 7 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `qt/full@1` | 3 | 45.7 [45.7–49.4] | 53.3 | 39.8 | 62 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `qt/bar+8fps@1` | 3 | 39.9 [39.8–39.9] | 45.5 | 35.8 | 42 | 5 | 0.45 [0.45–0.46] | 70.3 | 8.0 |
| `qt/panel+60fps@1` | 3 | 41.0 [40.9–41.2] | 47.2 | 36.3 | 54 | 7 | 8.03 [7.81–8.25] | 2321.1 | 61.3 |
| `cairo/bar@1.5` | 3 | 8.7 [8.7–8.7] | 14.8 | 4.2 | 22 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/island@1.5` | 3 | 8.7 [8.7–8.8] | 14.6 | 4.2 | 16 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/panel@1.5` | 3 | 12.2 [12.2–12.3] | 19.2 | 6.8 | 21 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/full@1.5` | 3 | 10.7 [10.6–10.7] | 18.6 | 4.3 | 24 | 2 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `cairo/bar+8fps@1.5` | 3 | 8.9 [8.9–8.9] | 15.0 | 4.3 | 22 | 2 | 0.25 [0.24–0.26] | 16.0 | 8.0 |
| `cairo/panel+60fps@1.5` | 3 | 13.2 [13.2–13.2] | 21.0 | 6.9 | 24 | 2 | 6.07 [5.91–6.48] | 120.1 | 60.0 |
| `gtk4/bar@1.5` | 3 | 20.6 [20.6–20.7] | 27.1 | 15.7 | 33 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `gtk4/panel@1.5` | 3 | 29.4 [29.2–29.4] | 36.8 | 23.4 | 54 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `gtk4/full@1.5` | 3 | 22.4 [22.4–22.5] | 30.8 | 15.6 | 44 | 5 | 0.00 [0.00–0.00] | 0.0 | 0.0 |
| `gtk4/bar+8fps@1.5` | 3 | 20.7 [20.6–20.9] | 27.3 | 15.6 | 52 | 5 | 0.49 [0.49–0.50] | 16.0 | 8.0 |
| `gtk4/panel+60fps@1.5` | 3 | 376.9 [375.3–379.2] | 717.3 | 38.0 | 57 | 5 | 33.33 [31.67–33.49] | 120.8 | 59.7 |

| microbench | text | scale | px | runs | median µs (min–max over runs) | p95 µs | CPU @60 fps |
|---|---|--:|---|--:|---|--:|--:|
| bar_full_redraw | pango | 1 | 1366x34 | 3 | 250 (236–256) | 311 | 1.50% |
| bar_sprite_clip_only_redraw | pango | 1 | 26x26 | 3 | 100 (76–130) | 130 | 0.60% |
| bar_sprite_damage_cull_redraw | pango | 1 | 26x26 | 3 | 26 (21–36) | 34 | 0.16% |
| panel_full_redraw | pango | 1 | 420x520 | 3 | 790 (742–1129) | 1232 | 4.74% |
| panel_slide_blit_cached | pango | 1 | 420x520 | 3 | 386 (363–560) | 431 | 2.32% |
| panel_cpu_box_blur_3pass_r8 | pango | 1 | 420x520 | 3 | 12141 (11916–13394) | 16478 | 72.84% |
| bar_full_redraw | pango | 1.25 | 1708x43 | 3 | 180 (168–250) | 233 | 1.08% |
| bar_sprite_clip_only_redraw | pango | 1.25 | 38x38 | 3 | 80 (70–119) | 113 | 0.48% |
| bar_sprite_damage_cull_redraw | pango | 1.25 | 38x38 | 3 | 20 (20–30) | 28 | 0.12% |
| panel_full_redraw | pango | 1.25 | 525x650 | 3 | 1011 (997–1028) | 1459 | 6.07% |
| panel_slide_blit_cached | pango | 1.25 | 525x650 | 3 | 576 (571–602) | 657 | 3.46% |
| panel_cpu_box_blur_3pass_r8 | pango | 1.25 | 525x650 | 3 | 20000 (19812–20320) | 31028 | 120.00% |
| bar_full_redraw | pango | 1.5 | 2049x51 | 3 | 192 (189–317) | 234 | 1.15% |
| bar_sprite_clip_only_redraw | pango | 1.5 | 38x38 | 3 | 79 (77–80) | 104 | 0.48% |
| bar_sprite_damage_cull_redraw | pango | 1.5 | 38x38 | 3 | 22 (22–23) | 29 | 0.13% |
| panel_full_redraw | pango | 1.5 | 630x780 | 3 | 1177 (1148–1178) | 1323 | 7.06% |
| panel_slide_blit_cached | pango | 1.5 | 630x780 | 3 | 872 (864–876) | 948 | 5.23% |
| panel_cpu_box_blur_3pass_r8 | pango | 1.5 | 630x780 | 3 | 28954 (28425–29087) | 44998 | 173.73% |
| fullscreen_surface_repaint | pango | 1 | 1920x1080 | 3 | 585 (532–796) | 736 | 3.51% |
| fullscreen_surface_sprite_damage_cull | pango | 1 | 26x26 | 3 | 25 (22–39) | 35 | 0.15% |
| bar_full_redraw | cairo | 1 | 1366x34 | 3 | 84 (80–92) | 116 | 0.50% |
| bar_sprite_clip_only_redraw | cairo | 1 | 26x26 | 3 | 16 (15–16) | 30 | 0.09% |
| bar_sprite_damage_cull_redraw | cairo | 1 | 26x26 | 3 | 6 (5–6) | 7 | 0.03% |
| panel_full_redraw | cairo | 1 | 420x520 | 3 | 460 (449–493) | 558 | 2.76% |
| panel_slide_blit_cached | cairo | 1 | 420x520 | 3 | 383 (368–386) | 451 | 2.30% |
| panel_cpu_box_blur_3pass_r8 | cairo | 1 | 420x520 | 3 | 12449 (12291–12614) | 19559 | 74.70% |
| bar_full_redraw | cairo | 1.25 | 1708x43 | 3 | 111 (107–114) | 131 | 0.66% |
| bar_sprite_clip_only_redraw | cairo | 1.25 | 38x38 | 3 | 17 (15–17) | 20 | 0.10% |
| bar_sprite_damage_cull_redraw | cairo | 1.25 | 38x38 | 3 | 6 (6–7) | 7 | 0.04% |
| panel_full_redraw | cairo | 1.25 | 525x650 | 3 | 680 (650–766) | 805 | 4.08% |
| panel_slide_blit_cached | cairo | 1.25 | 525x650 | 3 | 605 (575–608) | 680 | 3.63% |
| panel_cpu_box_blur_3pass_r8 | cairo | 1.25 | 525x650 | 3 | 19694 (19582–20433) | 31681 | 118.16% |
| bar_full_redraw | cairo | 1.5 | 2049x51 | 3 | 130 (126–210) | 208 | 0.78% |
| bar_sprite_clip_only_redraw | cairo | 1.5 | 38x38 | 3 | 17 (17–28) | 27 | 0.10% |
| bar_sprite_damage_cull_redraw | cairo | 1.5 | 38x38 | 3 | 7 (7–10) | 11 | 0.04% |
| panel_full_redraw | cairo | 1.5 | 630x780 | 3 | 869 (838–876) | 1415 | 5.21% |
| panel_slide_blit_cached | cairo | 1.5 | 630x780 | 3 | 891 (857–902) | 1317 | 5.35% |
| panel_cpu_box_blur_3pass_r8 | cairo | 1.5 | 630x780 | 3 | 30783 (29020–31679) | 47661 | 184.70% |
| fullscreen_surface_repaint | cairo | 1 | 1920x1080 | 3 | 484 (461–586) | 536 | 2.90% |
| fullscreen_surface_sprite_damage_cull | cairo | 1 | 26x26 | 3 | 8 (8–14) | 9 | 0.05% |

| dependency probe | PSS KB | Δ vs null KB | RSS KB | Δ RSS KB | note |
|---|--:|--:|--:|--:|---|
| null | 322 | 0 | 1420 | 0 |  |
| cairo | 3016 | 2694 | 4556 | 3136 | image surface 1366x34 (0.18 MB) + one arc fill |
| pango | 11246 | 10924 | 13108 | 11688 | pangocairo layout + render one string (fontconfig + font load + shaping included) |
| rsvg | 14382 | 14060 | 15972 | 14552 | librsvg: parse + render one 24x24 SVG icon |
| systemd | 1178 | 856 | 3220 | 1800 | libsystemd: sd_bus_open_user() connected to a session bus |
| pulse | 3526 | 3204 | 5180 | 3760 | libpulse: mainloop + context created (not connected: no server in sandbox) |
| pipewire | 2601 | 2279 | 5716 | 4296 | libpipewire: connected to a daemon, registry bound, one core roundtrip |
