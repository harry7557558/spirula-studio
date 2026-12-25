# Stopping and resuming training

A training run can be stopped and continued later, in the GUI or on the command
line. Nothing about the result differs from an uninterrupted run except the
wall-clock gap: the optimizer state, step counter and learning-rate schedule
all carry on from where they stopped.

## In the desktop app

1. While training, press **Stop** and choose **Stop and Save**. The current
   step finishes and a checkpoint is written into the run's output folder, for
   example `outputs/<run>/<run>.tar`, next to its `config.json`.
2. Later, choose **File > Resume Training...** or **Resume Training...** on the
   Home screen, and pick that run folder. You can also pick a specific
   retained `<run>_step-*.tar` file (legacy `step-*.ckpt` folders also work).
3. The run's dataset opens on the training screen with the run's own settings,
   and the seed line reads that the Gaussians come from the checkpoint. Press
   **Start** to continue from the saved step toward the run's original step
   count. New checkpoints, logs and evaluation images go into the same run folder.

If a folder cannot be resumed, a dialog explains why. Typical reasons are a
checkpoint saved without optimizer state (see below), a missing `config.json`,
or a dataset folder that has since been moved or deleted.

Opening a different dataset clears the pending resume, so a checkpoint is never
applied to the wrong scene. Settings can still be changed before pressing
Start. Layout changes such as a different SH degree, lobe count or splat cap
are adapted on load, as with `--resume`; a lobe the checkpoint lacks starts
fresh.

## What a save contains

`<run>.ply` contains filtered, dequantized splats for viewing and export;
`<run>.tar` contains the native training state. Both sit beside `config.json`.
With `save_only_latest_checkpoint=false`, both names gain `_step-000012000`
for that step. There is one PLY per checkpoint, without links or copies.

Periodic saves capture the state before the next training step. When host
memory headroom permits, they write that snapshot in the background while
training continues; otherwise they stream bounded chunks synchronously.
Host memory headroom is the smaller of free RAM and what a memory limit on the
process leaves: a cgroup on Linux, a job object on Windows. If a background write is still
running when the next save is due, training waits for it, so saves never queue
and only one snapshot is held at a time. The PLY writer filters and packs on the CPU and applies Y-up conversion as
configured; Spirula reverses that conversion when decoding the PLY.

A periodic save that fails is reported and training continues; the next one is
the retry. If the final save fails, the run fails. A run whose loss diverges
stops with an error and saves nothing more.

All output streams close successfully under `.tmp` names before any output
is published. The PLY goes first, then `background.webp` if present, then the
TAR. Each replacement is atomic, but readers opening files during the
replacement burst can see a mix of generations.

A checkpoint written **when a run is stopped before its last step** always
holds everything needed to continue: the world parameters, optimizer state and
`full_resume` marker. That is true whatever **Save resumable checkpoints**
(`save_full_checkpoint`) is set to, because stopping early means you intend to
come back.

While only the newest checkpoint is kept (`save_only_latest_checkpoint`, the
default), each periodic checkpoint holds the optimizer state too, so a run that
crashed or was killed continues from its last save. It is replaced by the next
one, so this costs disk space only until the run ends: with a 1M-splat cap it
is about 330 MB, since it stores every splat slot.

The final checkpoint of a run that reached its step count, and the older
checkpoints kept when only the newest is not, follow `save_full_checkpoint`.
With it off they are smaller, without optimizer state: they hold the finished
splats for viewing, export and meshing, but cannot continue training.

**Stop without saving** waits for any periodic save already in progress but
does not start a final save. `steps_per_save = 0` disables all checkpoints.

## On the command line

```text
spirula train --resume outputs/<run>
spirula train --resume outputs/<run>/<run>_step-000012000.tar
spirula train synthetic --resume outputs/run
```

Passing a run folder picks its latest checkpoint. Settings come from the run's
`config.json`. A positional preset such as `synthetic` reapplies its overrides
to those settings. Explicit command-line flags take precedence over both.
`--finish-command` is never read back, so a resume runs one only if it is given one
again. The GUI uses the same code path (`ckpt::build_resume_config`,
`src/checkpoint/Resume.h`).

Ctrl-C during `spirula train` works like **Stop and Save**: the current step
finishes, a resumable checkpoint is written and the command prints the line
that continues it. A second Ctrl-C quits at once without saving. With
`steps_per_save = 0` there is nothing to save, and Ctrl-C quits at once.

SIGTERM does the same, as do SIGHUP on Linux and macOS and, on Windows,
Ctrl-Break and closing the console window. Windows allows about 5 seconds after
a close: a save that takes longer is cut off and the previous checkpoint stays.
