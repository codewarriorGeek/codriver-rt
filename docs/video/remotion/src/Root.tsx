import React from "react";
import { Composition } from "remotion";
import { CoDriverVideo } from "./Video";
import data from "./data.json";

const total = data.scenes.reduce((n, s) => n + s.duration, 0);

export const Root: React.FC = () => (
  <Composition id="CoDriver" component={CoDriverVideo} durationInFrames={total} fps={data.fps} width={2560} height={1440} />
);
