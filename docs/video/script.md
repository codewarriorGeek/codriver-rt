# CoDriver RT: story script v3 (for approval)

About 2:50. Narrator: Trevor, first person, plain speech. All cab audio is the real recording from QNX.
The story: a driver needs answers on the road; AI is unpredictable; the safety warning must win every time. We show it winning, then try to break it.

## 1. Cold open (0:00 to 0:12): the real moment, no narration

Black screen, then the live cab display fades in. Small text in a corner: "Recorded on QNX 8.0. Nothing staged."

- DRIVER (recorded): "What's my fuel range, Loomy?"
- LOOMY (recorded) starts answering: "You have about 1,060 miles of..."
- The warning cuts in: beeps, "BRAKE! Vehicle stopping ahead." The screen flashes red.

Hold for one second on the red banner. Cut to black.

## 2. Why that matters (0:12 to 0:35)

On screen: a black card with large text "6". Under it: "I-70, Ohio. 14 November 2023." Source line: NTSB report HIR-25-05.

> **Narrator:** That warning has to win. Every time.
>
> In November 2023, on Interstate 70 in Ohio, a truck drove into slow traffic at seventy-two miles an hour. Six people died. The investigators said a warning could have helped.

## 3. The problem (0:35 to 0:58)

On screen: the cab display, calm.

> **Narrator:** Drivers still need answers on the road: how many hours they have left, where to park tonight, how far the fuel will go. Talking is safer than reaching for a phone, and a small AI model can do the talking.
>
> The catch is that AI is the least predictable software a truck has ever carried. It can stall, max out every core, or crash. So I built CoDriver RT on QNX to make one thing a guarantee, not a hope: the warning comes first.

## 4. One real drive (0:58 to 1:45)

On screen: the live cab display, with the conversation on the right.

> **Narrator:** This is one real drive. Speech recognition, the AI and the voice all run on the QNX target, with no network.

- DRIVER: "Loomy, how long can I still drive today?"
- LOOMY: "You can drive for 2 hours 30 minutes before your required break is due."
- (the warning moment from the cold open, now seen in full)

> **Narrator:** The warning reached the speaker two hundred microseconds after the radar frame. Loomy stopped mid-sentence.

- LOOMY, once the road is clear: "Earlier you asked about fuel. You have about 1,060 miles of range..."

> **Narrator:** A lot of drivers would rather ask in Spanish. So Loomy listens and answers in Spanish too.

- DRIVER: "Lumi, ¿hay una parada de camiones cerca?" (caption: Loomy, is there a truck stop nearby?)
- LOOMY: "Hay una parada de camiones cerca: Great Lakes, a 9 millas adelante." (caption: There's a truck stop nearby: Great Lakes, 9 miles ahead.)

## 5. Trying to break it (1:45 to 2:35)

> **Narrator:** One good demo can be luck. So I tried to break it.

- On screen: latency chart.
  > I fired three thousand hazards per run, with the AI generating and every core maxed out. The median time from radar frame to warning sound was sixty-four microseconds.
- On screen: the one-priority comparison.
  > Then I ran the same code with everything at one priority. The median went to nineteen milliseconds, and thirty warnings never sounded at all. That gap is what QNX's scheduling buys you.
- On screen: crash recovery.
  > I crashed the safety monitor in the middle of a drive. It was back in forty-eight milliseconds.
- On screen: security policy.
  > I made the AI try four hundred things it must never do, like writing to the truck's data bus. QNX's security policy blocked every one.
- On screen: cab noise results.
  > And in real truck cab noise, whenever it heard a request, it did the right thing: a hundred and ninety-five out of a hundred and ninety-five.

## 6. Close (2:35 to 2:50)

On screen: the cab display fades to the end card: CoDriver RT, github.com/codewarriorGeek/codriver-rt.

> **Narrator:** So the AI can stall, or even crash, and the warning still comes first. CoDriver RT is built for fleet safety teams and the people who design truck cabs. The code and every measurement are on GitHub.

## Notes

- To make the cold open show Loomy being cut mid-sentence, I re-record the drive with the fuel question asked two seconds earlier. The run used now has the warning arrive just before the answer started, so it was held back rather than cut.
- Before this renders, I fix the security finding about the speaker service, so the "400 things" claim covers the new check too.
