#!/usr/bin/env python3
"""Parity of src/yolo/ against onnxruntime on the same Ultralytics export.

    python3 tools/yolo/compare_ort.py --onnx yolo26n-seg.onnx --image IMG --dir DIR \
        --test build_vulkan/yolo_test.exe [--size 640] [--stages] [--fast]

Writes DIR/input.npy (a centre-padded letterbox, what Ultralytics' predictor
feeds the exported graph), runs yolo_test on it with f32 weights and no tensor
cores (--fast keeps the shipping configuration), then compares the head over
EVERY anchor -- the graph's own pre-selection tensor is exposed as an output --
and the prototypes, and with --stages each layer's output as well.

    pip install onnx onnxruntime numpy pillow
"""
import argparse
import os
import subprocess
import sys

import numpy as np
import onnx
import onnxruntime as ort
from PIL import Image

STRIDES = (8, 16, 32)


def letterbox(path, size):
    img = Image.open(path).convert("RGB")
    w, h = img.size
    r = min(size / w, size / h)
    nw, nh = max(1, round(w * r)), max(1, round(h * r))
    img = img.resize((nw, nh), Image.BILINEAR)
    canvas = np.full((size, size, 3), 114, dtype=np.uint8)
    dw, dh = (size - nw) / 2, (size - nh) / 2
    top, left = round(dh - 0.1), round(dw - 0.1)
    canvas[top:top + nh, left:left + nw] = np.asarray(img)
    return canvas.transpose(2, 0, 1)[None].astype(np.float32) / 255.0


def rel_l2(a, b):
    return float(np.linalg.norm(a - b) / max(np.linalg.norm(b), 1e-12))


def sigmoid(x):
    with np.errstate(over="ignore"):      # a logit of -200 is a probability of 0, not a warning
        return 1.0 / (1.0 + np.exp(-x))


def report(name, ours, ref):
    print(f"  {name:<10} max |diff| {np.abs(ours - ref).max():.3e}   rel L2 {rel_l2(ours, ref):.3e}")


def consumers(graph):
    out = {}
    for n in graph.node:
        for i in n.input:
            out.setdefault(i, []).append(n)
    return out


def layer_outputs(graph):
    """The tensor each `/model.N/...` layer hands on: produced inside the layer,
    consumed outside it (or by the graph outputs)."""
    cons = consumers(graph)
    outs = set(o.name for o in graph.output)
    found = {}
    for n in graph.node:
        if not n.name.startswith("/model."):
            continue
        layer = n.name.split("/")[1]            # "model.9"
        for o in n.output:
            users = cons.get(o, [])
            if o in outs or any(not u.name.startswith("/" + layer + "/") for u in users):
                found.setdefault(layer, o)
    return found


def pre_selection_tensor(graph):
    """[1, A, 4 + nc + nm] before the top-k: the Transpose that feeds a Split."""
    cons = consumers(graph)
    for n in graph.node:
        if n.op_type == "Transpose" and any(u.op_type == "Split" for u in cons.get(n.output[0], [])):
            return n.output[0]
    raise SystemExit("no pre-selection Transpose -> Split in the graph; not an end2end export?")


def decode_ours(boxes, size):
    """Our raw distances to xyxy canvas pixels, level by level as the head wrote them."""
    out = np.zeros_like(boxes)
    off = 0
    for s in STRIDES:
        h, w = size // s, size // s
        ys, xs = np.meshgrid(np.arange(h) + 0.5, np.arange(w) + 0.5, indexing="ij")
        cx, cy = xs.reshape(-1), ys.reshape(-1)
        d = boxes[off:off + h * w]
        out[off:off + h * w, 0] = (cx - d[:, 0]) * s
        out[off:off + h * w, 1] = (cy - d[:, 1]) * s
        out[off:off + h * w, 2] = (cx + d[:, 2]) * s
        out[off:off + h * w, 3] = (cy + d[:, 3]) * s
        off += h * w
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--onnx", required=True)
    ap.add_argument("--image", required=True)
    ap.add_argument("--dir", required=True)
    ap.add_argument("--test", help="yolo_test executable; without it DIR must already hold a dump")
    ap.add_argument("--size", type=int, default=640)
    ap.add_argument("--stages", action="store_true")
    ap.add_argument("--fast", action="store_true", help="f16 weights and tensor cores, as shipped")
    a = ap.parse_args()
    a.onnx, a.dir = os.path.abspath(a.onnx), os.path.abspath(a.dir)
    if a.test:
        a.test = os.path.abspath(a.test)   # CreateProcess wants no relative forward-slash path

    os.makedirs(a.dir, exist_ok=True)
    x = letterbox(a.image, a.size)
    np.save(os.path.join(a.dir, "input.npy"), x)

    if a.test:
        env = dict(os.environ)
        if not a.fast:
            env["SS_YOLO_F32_WEIGHTS"] = "1"
            env["SS_NN_COOPMAT"] = "0"
        if a.stages:
            env["SS_YOLO_DUMP"] = os.path.join(a.dir, "stages")
            os.makedirs(env["SS_YOLO_DUMP"], exist_ok=True)
        cmd = [a.test, "--model", a.onnx, "--npy", os.path.join(a.dir, "input.npy"), "--dump", a.dir]
        print("$", " ".join(cmd))
        subprocess.run(cmd, env=env, check=True)

    model = onnx.load(a.onnx)
    g = model.graph
    extra = [pre_selection_tensor(g)]
    stage_names = layer_outputs(g) if a.stages else {}
    extra += list(stage_names.values())
    for name in extra:
        g.output.append(onnx.helper.make_tensor_value_info(name, onnx.TensorProto.FLOAT, None))
    sess = ort.InferenceSession(model.SerializeToString(), providers=["CPUExecutionProvider"])
    outs = sess.run(None, {sess.get_inputs()[0].name: x})
    names = [o.name for o in sess.get_outputs()]
    ref = dict(zip(names, outs))

    out0, out1 = ref["output0"][0], ref["output1"][0]          # [300, 38], [32, hp, wp]
    pre = ref[extra[0]][0]                                     # [A, 4 + nc + nm]

    boxes = np.load(os.path.join(a.dir, "boxes.npy"))
    scores = np.load(os.path.join(a.dir, "scores.npy"))
    coeff = np.load(os.path.join(a.dir, "coeff.npy"))
    protos = np.load(os.path.join(a.dir, "protos.npy"))        # [hp, wp, nm]
    nc, nm = scores.shape[1], coeff.shape[1]
    assert pre.shape == (boxes.shape[0], 4 + nc + nm), (pre.shape, boxes.shape, nc, nm)

    print(f"head over all {boxes.shape[0]} anchors:")
    report("boxes px", decode_ours(boxes, a.size), pre[:, :4])
    report("scores", sigmoid(scores), pre[:, 4:4 + nc])
    report("coeff", coeff, pre[:, 4 + nc:])
    report("protos", protos.transpose(2, 0, 1), out1)

    # The graph's own top-300, reproduced from our head: class ids and scores.
    probs = sigmoid(scores)
    k = min(300, probs.shape[0])
    top_anchor = np.argsort(-probs.max(axis=1), kind="stable")[:k]
    flat = probs[top_anchor].reshape(-1)
    idx = np.argsort(-flat, kind="stable")[:k]
    ours_cls, ours_score = idx % nc, flat[idx]
    ref_cls, ref_score = out0[:, 5].astype(int), out0[:, 4]
    keep = ref_score > 0.05
    same = (ours_cls[keep] == ref_cls[keep]).mean() if keep.any() else 1.0
    print(f"top-{k} selection: {int(keep.sum())} rows above 0.05, class agreement {100 * same:.1f}%, "
          f"max score |diff| {np.abs(ours_score[keep] - ref_score[keep]).max() if keep.any() else 0:.3e}")

    if a.stages:
        compare_stages(a, ref, stage_names)
    return 0


def compare_stages(a, ref, stage_names):
    print("stages:")
    for layer, name in sorted(stage_names.items(), key=lambda kv: int(kv[0].split(".")[1])):
        i = layer.split(".")[1]
        path = os.path.join(a.dir, "stages", f"m{i}.npy")
        if not os.path.exists(path):
            continue
        ours = np.load(path)                                # [H, W, C]
        r = ref[name][0]                                    # [C, H, W]
        if ours.shape != r.transpose(1, 2, 0).shape:
            print(f"  m{i:<8} shape {ours.shape} vs {r.shape}")
            continue
        report(f"m{i}", ours, r.transpose(1, 2, 0))


if __name__ == "__main__":
    sys.exit(main())
