# Video source

Remotion project for the demo video (`../script.md`). Media (the recorded run, narration WAVs, renders) stays out of git.

    npm install                                   # remotion 4.0.542, react 18
    python3 -P ../../../tools/video/make_slides.py ../../images   # the gallery images used as stills
    # record a run: stack up (tools/qnx/stack_up.sh), cab display (tools/dashboard/server.py), then
    python3 -P ../../../tools/video/capture_cab.py RUN --seconds 112 &
    python3 ../../../tools/demo/drive_and_talk.py ../../../tools/drive-sim/scenarios/money_shot.json RUN \
      --line 3 "Loomy, how long can I still drive today?" --line 12 "Where can I park tonight, Loomy?" \
      --line 28 "What's my fuel range, Loomy?" --clip 70 es6.wav --tail 15
    PTTS=/path/to/ptts python3 prep.py --run RUN  # narration (Phonon, Trevor) and src/data.json
    npx remotion render src/index.ts CoDriver out/raw.mp4 --codec=h264 --video-bitrate=16M
    ffmpeg -i out/raw.mp4 -c:v copy -af loudnorm=I=-14:TP=-1.5:LRA=11,aresample=48000 -ac 2 -c:a aac -b:a 320k -movflags +faststart out/codriver-1440p.mp4

`timing.json` in the run folder gets `speaker_offset` (seconds) after lining up the alert tone in `speaker.wav` with guardian's logged collision-warning time.
