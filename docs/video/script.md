# CoDriver RT demo video: current script (2:51)

Narration: Trevor (Phonon). Live part: one real recorded run on QNX 8.0 (11 Dec), driver and cab audio as recorded.

## 0:00  hook
On screen: big "6", people died on I-70 in Ohio on 14 Nov 2023, when a truck at 72 mph drove into slow traffic. (source: NTSB report HIR-25-05: driver inattention; an alert to slowed traffic ahead could have helped)
> Narrator: November 2023, I-70, Ohio. A truck drove into slow traffic at 72 mph. Six people died. Investigators said a warning could have helped.

## 0:13  problem
On screen: cab_display_collision_warning.png
> Narrator: Drivers also need answers without taking their eyes off the road: how long they can still drive, where to park tonight, how far the fuel goes.
> Narrator: A language model can answer. But it is the least predictable software a truck has ever run. It can take seconds, hog every processor, or crash.
> Narrator: So a truck maker asks one question: can it ever delay a collision warning?

## 0:38  intro
On screen: CoDriver RT, An offline voice co-pilot on QNX 8.0 that can never delay a safety alert
> Narrator: CoDriver RT is built so it cannot. Here is one real run on QNX 8, fully offline.

## 0:47  live1
Live run 2.5 to 16.0 s; on the right panel:
- DRIVER: Loomy, how long can I still drive today?
- LOOMY: You can drive for 2 hours 30 minutes before your required break is due.

## 1:00  live2
Live run 29.5 to 39.5 s; on the right panel:
- DRIVER: What's my fuel range, Loomy?
- ALERT: BRAKE! Vehicle stopping ahead
- LOOMY: (answer held back during the warning)

## 1:10  live3
Live run 40.5 to 55.8 s; on the right panel:
- LOOMY: Earlier you asked about fuel. You have about 1060 miles of range with the current 58 percent fuel level.
> Narrator: The warning reached the speaker 210 µs after the radar frame. The answer waited.

## 1:25  live4
Live run 69.5 to 82.0 s; on the right panel:
- DRIVER: Lumi, ¿hay una parada de camiones cerca?  (Loomy, is there a truck stop nearby?)
- LOOMY: Hay una parada de camiones cerca: Great Lakes, a 9 millas adelante.  (There is a truck stop nearby: Great Lakes, 9 miles ahead.)

## 1:38  latency
On screen: 03_alert_latency.png
> Narrator: We fired 3,000 hazards per run. With the model generating and every processor saturated, the median time from radar frame to alert sound was 64 µs.

## 1:50  naive
On screen: 04_one_priority_vs_qnx.png
> Narrator: Run the same software at one priority, and the median jumps to 19 ms, and 30 hazards are never announced.

## 1:59  secpol
On screen: 05_security_policy.png
> Narrator: The assistant runs on a processor budget, as its own user, under a QNX security policy. Of 400 forbidden actions, like writing to the vehicle bus, all 400 were refused.

## 2:13  crash
On screen: 06_crash_recovery.png
> Narrator: Crash the safety monitor, and it is back in 48 ms. The next warning fires normally.

## 2:21  noise
On screen: 08_cab_noise.png
> Narrator: We tested it in real truck cab noise. Every request it heard went to the right tool, 195 of 195, and noise alone never woke it.

## 2:33  features
On screen: 07_qnx_features.png
> Narrator: Each guarantee is a QNX primitive, and each number has a command that reproduces it.

## 2:40  end
On screen: CoDriver RT, For fleet safety teams and truck makers' cockpit teams, github.com/codewarriorGeek/codriver-rt
> Narrator: Built for fleet safety teams and truck makers' cockpit engineers.
> Narrator: CoDriver RT. An AI co-pilot that never gets in the way of safety.
