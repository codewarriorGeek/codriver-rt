import React from "react";
import { AbsoluteFill, Audio, Easing, Img, interpolate, Sequence, staticFile, useCurrentFrame } from "remotion";
import { loadFont } from "@remotion/google-fonts/Geist";
import { loadFont as loadMono } from "@remotion/google-fonts/GeistMono";
import data from "./data.json";

const { fontFamily } = loadFont("normal", { weights: ["400", "500", "600", "700", "800"], subsets: ["latin", "latin-ext"] });
const { fontFamily: mono } = loadMono("normal", { weights: ["400", "500"], subsets: ["latin"] });

const C = { bg: "#0d1117", panel: "#161b22", line: "#2b3440", text: "#e6edf3", dim: "#8b98a5", ok: "#3fb950",
  bad: "#f85149", accent: "#58a6ff", assist: "#a371f7", warn: "#d29922" };

type Line = { text: string; src: string; from: number; dur: number };
type Frame = { src: string; at: number };
type Clip = { src: string; from: number; startFrom: number; dur: number; volume?: number };
type Cap = { who: string; text: string; from: number; dur: number };
type Scene = {
  name: string; kind: string; duration: number; lines: Line[];
  image?: string; big?: string; title?: string; sub?: string; source?: string;
  frames?: Frame[]; clips?: Clip[]; caps?: Cap[]; badges?: Cap[]; note?: string; intro?: string;
};
const scenes = data.scenes as Scene[];

const clamp = { extrapolateLeft: "clamp" as const, extrapolateRight: "clamp" as const };
const fadeIn = (f: number, s = 0, l = 12) => interpolate(f, [s, s + l], [0, 1], clamp);
const rise = (f: number, s = 0, l = 18) => interpolate(f, [s, s + l], [36, 0], { ...clamp, easing: Easing.out(Easing.cubic) });

const Voice: React.FC<{ lines: Line[] }> = ({ lines }) => (
  <>{lines.map((l) => (
    <Sequence key={l.src} from={l.from} durationInFrames={l.dur + 2} layout="none"><Audio src={staticFile(l.src)} /></Sequence>
  ))}</>
);

const Captions: React.FC<{ lines: Line[]; right?: number }> = ({ lines, right = 0 }) => {
  const f = useCurrentFrame();
  const line = [...lines].reverse().find((l) => f >= l.from);
  if (!line) return null;
  const end = line.from + line.dur + 6;
  const opacity = Math.min(fadeIn(f, line.from, 6), interpolate(f, [end, end + 6], [1, 0], clamp));
  return (
    <div style={{ position: "absolute", left: 0, right, bottom: 54, display: "flex", justifyContent: "center", opacity }}>
      <div style={{ maxWidth: 2100, padding: "20px 38px", borderRadius: 22, background: "rgba(5,8,12,0.88)",
        border: `1px solid ${C.line}`, color: "#fff", fontFamily, fontSize: 48, fontWeight: 500, lineHeight: 1.3, textAlign: "center" }}>
        {line.text}
      </div>
    </div>
  );
};

const CardScene: React.FC<{ s: Scene }> = ({ s }) => {
  const f = useCurrentFrame();
  return (
    <AbsoluteFill style={{ background: C.bg, justifyContent: "center", padding: "0 220px", fontFamily, color: C.text }}>
      {s.big && <div style={{ fontSize: 210, fontWeight: 800, color: C.bad, letterSpacing: "-0.02em", opacity: fadeIn(f, 4), transform: `translateY(${rise(f, 4)}px)` }}>{s.big}</div>}
      {s.title && <div style={{ fontSize: 76, fontWeight: 700, lineHeight: 1.15, marginTop: 24, opacity: fadeIn(f, 16), transform: `translateY(${rise(f, 16)}px)` }}>{s.title}</div>}
      {s.sub && <div style={{ fontSize: 44, color: C.dim, marginTop: 30, opacity: fadeIn(f, 30) }}>{s.sub}</div>}
      {s.source && <div style={{ position: "absolute", left: 220, bottom: 330, fontSize: 30, color: C.dim, opacity: fadeIn(f, 40) }}>Source: {s.source}</div>}
    </AbsoluteFill>
  );
};

const ImageScene: React.FC<{ s: Scene }> = ({ s }) => {
  const f = useCurrentFrame();
  const z = interpolate(f, [0, s.duration], [1.0, 1.035], clamp);
  return (
    <AbsoluteFill style={{ background: C.bg, opacity: fadeIn(f, 0, 8) }}>
      <Img src={staticFile(s.image!)} style={{ width: 2560, height: 1440, transform: `scale(${z})`, transformOrigin: "50% 40%" }} />
    </AbsoluteFill>
  );
};

const LiveScene: React.FC<{ s: Scene }> = ({ s }) => {
  const f = useCurrentFrame();
  const frames = s.frames ?? [];
  const cur = [...frames].reverse().find((x) => x.at <= f) ?? frames[0];
  const caps = (s.caps ?? []).filter((c) => f >= c.from).slice(-4);
  const badge = [...(s.badges ?? [])].reverse().find((b) => f >= b.from && f < b.from + b.dur);
  const W = 1829; // 2560x2016 capture scaled to 1440 high
  return (
    <AbsoluteFill style={{ background: C.bg, fontFamily, color: C.text }}>
      {cur && <Img src={staticFile(cur.src)} style={{ position: "absolute", left: 0, top: 0, width: W, height: 1440 }} />}
      {s.intro && (
        <div style={{ position: "absolute", left: 0, top: 0, width: W, height: 1440, display: "flex", alignItems: "center", justifyContent: "center",
          background: "rgba(5,8,12,0.78)", opacity: interpolate(f, [0, 8, 96, 112], [1, 1, 1, 0], clamp) }}>
          <div style={{ maxWidth: 1500, textAlign: "center", fontFamily, color: C.text }}>
            <div style={{ fontSize: 34, letterSpacing: "0.14em", color: C.ok, fontWeight: 700 }}>RECORDED ON QNX 8.0 · NOTHING STAGED</div>
            <div style={{ fontSize: 76, fontWeight: 750, lineHeight: 1.18, marginTop: 26 }}>{s.intro}</div>
          </div>
        </div>
      )}
      <div style={{ position: "absolute", left: W, top: 0, width: 2560 - W, height: 1440, borderLeft: `2px solid ${C.line}`,
        background: C.panel, padding: "44px 40px", display: "flex", flexDirection: "column", gap: 26 }}>
        <div style={{ display: "flex", alignItems: "center", gap: 16, fontSize: 30, fontWeight: 700, letterSpacing: "0.1em", color: C.ok }}>
          <span style={{ width: 20, height: 20, borderRadius: 10, background: C.bad, opacity: 0.5 + 0.5 * Math.abs(Math.sin(f / 9)) }} />
          LIVE RUN · QNX 8.0
        </div>
        <div style={{ fontSize: 26, color: C.dim, lineHeight: 1.35 }}>One real recording. Speech recognition, language model and voice all run on the QNX target, offline.</div>
        {s.note && <div style={{ fontSize: 26, color: C.warn, fontFamily: mono, opacity: fadeIn(f, 6, 10) }}>{s.note}</div>}
        <div style={{ display: "flex", flexDirection: "column", gap: 22, marginTop: 10 }}>
          {caps.map((c, i) => (
            <div key={c.from + c.who} style={{ opacity: fadeIn(f, c.from, 8), transform: `translateY(${rise(f, c.from, 12)}px)` }}>
              <div style={{ fontSize: 24, fontWeight: 700, letterSpacing: "0.12em",
                color: c.who === "DRIVER" ? C.accent : c.who === "ALERT" ? C.bad : C.assist }}>{c.who}</div>
              <div style={{ fontSize: c.who === "ALERT" ? 40 : 36, fontWeight: c.who === "ALERT" ? 800 : 500, lineHeight: 1.25,
                color: c.who === "ALERT" ? C.bad : C.text, opacity: i < caps.length - 1 ? 0.62 : 1 }}>{c.text}</div>
            </div>
          ))}
        </div>
        {badge && (
          <div style={{ marginTop: "auto", padding: "22px 24px", borderRadius: 16, border: `2px solid ${C.ok}`, opacity: fadeIn(f, badge.from, 8) }}>
            <div style={{ fontSize: 24, color: C.dim, letterSpacing: "0.1em", fontWeight: 700 }}>{badge.who}</div>
            <div style={{ fontSize: 46, fontWeight: 800, color: C.ok, fontFamily: mono }}>{badge.text}</div>
          </div>
        )}
      </div>
      {(s.clips ?? []).map((c) => (
        <Sequence key={c.src + c.from} from={c.from} durationInFrames={c.dur} layout="none">
          <Audio src={staticFile(c.src)} startFrom={c.startFrom} volume={c.volume ?? 1} />
        </Sequence>
      ))}
    </AbsoluteFill>
  );
};

const EndScene: React.FC<{ s: Scene }> = ({ s }) => {
  const f = useCurrentFrame();
  return (
    <AbsoluteFill style={{ background: C.bg, justifyContent: "center", alignItems: "center", fontFamily, color: C.text, textAlign: "center" }}>
      <div style={{ fontSize: 140, fontWeight: 800, opacity: fadeIn(f, 2), transform: `translateY(${rise(f, 2)}px)` }}>CoDriver RT</div>
      <div style={{ fontSize: 50, color: C.dim, marginTop: 20, opacity: fadeIn(f, 14) }}>{s.title}</div>
      <div style={{ fontSize: 44, marginTop: 70, fontFamily: mono, color: C.accent, opacity: fadeIn(f, 26) }}>github.com/codewarriorGeek/codriver-rt</div>
      <div style={{ fontSize: 34, marginTop: 30, color: C.dim, opacity: fadeIn(f, 34) }}>{s.sub}</div>
    </AbsoluteFill>
  );
};

export const CoDriverVideo: React.FC = () => {
  let at = 0;
  return (
    <AbsoluteFill style={{ background: C.bg }}>
      {scenes.map((s) => {
        const from = at;
        at += s.duration;
        const Body = s.kind === "card" ? CardScene : s.kind === "live" ? LiveScene : s.kind === "end" ? EndScene : ImageScene;
        return (
          <Sequence key={s.name} from={from} durationInFrames={s.duration}>
            <Body s={s} />
            <Voice lines={s.lines} />
            <Captions lines={s.lines} right={s.kind === "live" ? 731 : 0} />
          </Sequence>
        );
      })}
    </AbsoluteFill>
  );
};
