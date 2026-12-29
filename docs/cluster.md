# Share Batch work across machines

Use one machine as the **coordinator**. It owns the inputs, job history and results. Other machines join as **workers**. The coordinator can also do work. Neither a shared drive nor a copy of the dataset on each worker is required.

Use the same Spirula build on every machine and a trusted local network or VPN. Do not expose the service to the internet. **Tested on Windows. macOS and Linux are untested.**

## Pair a worker

1. On the coordinator, open **Machines**, choose a name and turn on **Share work**. Choose **Add machine**.
2. On the worker, open **Machines → Join as worker**. Pick the coordinator, or enter its address and port. Discovery stays on the local network segment. The default port is `47821`.
3. Enter the code on the worker and choose **Join coordinator**. Check that its card is online on the coordinator. Use a new code for each worker.

A code works once and expires after 10 minutes or five failed attempts. Only share it with the intended worker. Leave the code blank to reconnect to the **last paired coordinator**, even if its address has changed. Use a new code to switch coordinators.

**Remove machine** revokes pairing. **Leave coordinator** disconnects a worker; **Stop sharing** shuts down the host. These actions can interrupt work.

From a terminal, start the coordinator and leave the process running:

```sh
spirula cluster host --name Studio
```

In another terminal on the coordinator, run `spirula cluster code`. On the worker:

```sh
spirula cluster find
spirula cluster join 192.168.1.10 --name Desk
```

Replace the example address with the coordinator's address. Omit it to use discovery. Enter the code at the prompt or via standard input, never as an argument. Keep the worker running. To reconnect, use `spirula cluster join 192.168.1.10 --reconnect` instead.

There is one controller per user profile. A GUI host can be managed from the CLI in the same profile; don't start a second host. Add `--json` to a command for a machine-readable reply.

## Choose machines and measure them

Open a card to inspect free space, RAM, CPUs, GPUs and current work. **Limits** caps new work. **Pause new work** lets existing work finish. In **Cache**, **Check models** shows coordinator files and estimated cache availability. Select required model files on the coordinator before submitting. Workers receive required files automatically, including selected SAM 3 weights. No second download or license prompt is needed on the worker.

Check the machines to measure, select tests under **Benchmarks**, then choose **Run benchmarks**. The defaults measure network, disk and training speed with generated data. The CLI defaults to this machine; `--all` skips unavailable machines. Repeat outdated measurements before relying on their estimates.

```sh
spirula cluster nodes
spirula cluster limits Desk
spirula cluster limits Desk --cores 8 --ram 17179869184 --gpus 0
spirula cluster bench --all
spirula cluster bench Studio Desk --only disk train
spirula cluster models Desk
spirula cluster cache Desk
```

CLI disk and RAM limits are in bytes; the GUI uses GiB. Setting limits replaces the entire set. Use `limits Desk --reset` to remove them. `--gpus none` excludes GPU work. Other benchmark names are `network`, `extract`, `match`, `geometry`, `mask` and `mesh`.

## Try a generated job

From the source tree, with `spirula` on your path and the paired worker named `Desk`,
use a directory that does not exist yet:

```sh
python tools/cluster_example.py example
spirula cluster run example/job.json --nodes Desk --preview
spirula cluster run example/job.json --nodes Desk
spirula cluster status --json
```

The optional Python 3 script uses only the standard library. It makes 12 synthetic
images, a COLMAP text model and a 32-step job. Check that the preview assigns
the run to `Desk` and that its result returns to `example/results`. This tests
delivery, not reconstruction quality. The app itself doesn't need Python.

## Preview and run

In **Batch → Run on → Machines**, check the machines to use. Choose **Checked rows** for compatible dataset and training rows, or **Job file (JSON)** for a saved job. Use the same sources and dataset settings for rows creating one dataset. Choose an output folder separate from the inputs. Preview the job, check each assignment and its peak disk estimate, then choose **Run on machines**.

The planner checks availability, limits, disk, RAM, VRAM and capabilities before estimating finish times from speeds and missing data. A faster machine can be a worse choice if it needs a large transfer. Each GPU runs at most one GPU task at a time. Comparisons use the same GPU model unless you select **Allow different GPU models** (`--mixed-gpus`); changing models can affect results.

Save this example as `job.json` next to an existing dataset folder named `scene`. Relative `dataset` and `output` paths start at the job file’s folder. Training inputs such as `init_ply` are relative to the dataset.

Give each run a unique ID. Copy only the training settings you want from `config.json`, not the entire file. Workers reject settings they control themselves.

```json
{
  "dataset": "scene",
  "output": "results",
  "runs": [
    {"id": "baseline", "config": {"num_iterations": 1000, "sampling_seed": 47, "eval_lpips": false}},
    {"id": "alternate", "config": {"num_iterations": 1000, "sampling_seed": 47, "eval_lpips": false, "ssim_lambda": 0.3}}
  ]
}
```

To start from a folder of photos instead, point `dataset` at that folder and add `"prepare": {"pieces": 8, "pairs": "auto"}` at the top level. Use `"runs": []` with `prepare` to create just the dataset. Workers can share extraction and matching; one machine solves the cameras. The coordinator collects the reusable dataset and the results of each run.

To mesh an existing splat model, save a separate job file next to the model. Choose **Job file (JSON)** in Batch or pass it to `cluster run` as below. Checked mesh rows and camera presets are not used.

```json
{"mesh": {"checkpoint": "model.ply", "format": "ply"}, "output": "results"}
```

Only the splat PLY is sent, not the cameras or images. The surface can differ from a camera-guided mesh. PLY (the default) and GLB include vertex colors; OBJ has no color.

```sh
spirula cluster run job.json --nodes Studio Desk --preview
spirula cluster run job.json --nodes Studio Desk
spirula cluster status --json
```

Preview reads the inputs but does not start training. Keep them available and unchanged until the job finishes. Workers request missing files as needed. The cache can discard unused files, not data pinned by active tasks. Leave at least 10 GB free **in addition to** the estimated disk requirement. `cache Desk --clear` removes unused entries; later work may transfer them again.

**Split training is experimental.** For one run, select **Split training** and the number of equal parts, or add a top-level `"split_parts": 2` to a single-run job. The parts train separately and merge into one model. This can reduce quality. Use separate runs instead to compare settings.

## Follow, stop and recover

Use **Job progress** or `spirula cluster status` for the latest job. Supply a job ID to follow an older job. Check the reported output location for each finished task.

If a task is blocked, look for a failed or cancelled prerequisite. A pending task can need more space than the preview estimated once earlier stages finish. Check the reason beside the task, then free space, adjust limits or bring a suitable worker online. You do not need to resubmit it.

Use **Stop job** or `cancel` to request a clean stop. Resume continues each eligible training run from its last verified, returned checkpoint. Runs that have used all three attempts stay stopped. A lost worker may cost progress since the last returned checkpoint. If the coordinator exits, restart it under the same profile, name and port and check the existing job before submitting another one.

```sh
spirula cluster status JOB_ID
spirula cluster cancel JOB_ID
spirula cluster resume --job JOB_ID --nodes Desk
spirula cluster pause Desk
spirula cluster resume Desk
spirula cluster remove Desk
```

Replace `JOB_ID` with the ID returned by `run`. `resume Desk` accepts new work on Desk; it does not resume a stopped job. Run `spirula cluster leave` on the worker to disconnect, or `spirula cluster host --stop` on the coordinator to stop sharing.
