# Spirula Camera Import

## English

Imports the camera animation of a Spirula Studio render project (`autosave.json`) into Blender as camera keyframes.

### Install

1. `Edit > Preferences > Get Extensions`
2. Top-right dropdown → `Install from Disk`
3. Pick `blender/spirula_cam_import-1.0.0.zip`, then enable it

### Usage

Press `N` in the 3D viewport and look for the **Spirula** tab in the sidebar.

| Field | Meaning |
|---|---|
| Project | Path to `autosave.json`, inside the model's `renders/` folder |
| Camera | Camera name. With Reuse on, an existing camera of that name is reused; off creates a new one |
| Scale | How much the model was scaled up (100, 1000 …), about the world origin |
| Curve | Leave it on Automatic |
| Start Frame | Which frame the project's time 0 lands on |
| Scene | Apply the project's frame rate and resolution to the scene |
| Range | Set the timeline range to the length of this clip |

Then click **Import Camera Animation**.

### What it imports

Position, rotation, focal length, scene frame rate and resolution, timeline range.

The curve is rebuilt with Spirula's own maths: the Bezier handles are computed rather than sampled per frame, so the keys stay on the original time points and remain editable afterwards.

### Layout

    add-on/blender/spirula_cam_import/   the extension's source
    add-on/blender/spirula_cam_import-1.0.0.zip   the same, packed to install

To rebuild the zip after editing the source, archive the `spirula_cam_import`
folder itself (the manifest sits at its root).

### Compatibility

- Blender **4.2 and newer** (extension package; 4.1 and older cannot install it)
- Tested on **Blender 5.3**
- 4.2 / 4.3 untested

### Not done yet

- No model or gaussian splat import, camera only
- Fisheye, equisolid and equirect projections are not handled; they fall back to perspective
- Lens distortion is not imported
- Other render settings (background, fades, transitions, shots) are not imported

---

## 中文

把 Spirula Studio 渲染工程文件（`autosave.json`）里的相机动画，导入成 Blender 的相机关键帧。

### 安装

1. `编辑 > 偏好设置 > 获取扩展`
2. 右上角下拉菜单 → `从磁盘安装`
3. 选 `blender/spirula_cam_import-1.0.0.zip`，然后勾选启用

### 使用

3D 视图按 `N`，侧栏出现 **Spirula** 页签。

| 字段 | 作用 |
|---|---|
| Project | `autosave.json` 的路径，在模型的 `renders/` 目录下 |
| Camera | 相机名。Reuse 开着就复用同名相机，关掉则新建 |
| Scale | 模型整体被缩放过的倍数（100、1000…），以世界原点为轴 |
| Curve | 一般留 Automatic |
| Start Frame | 工程里的时间 0 落在第几帧 |
| Scene | 把工程的帧率和分辨率套到当前场景 |
| Range | 把时间轴范围改成这段动画的长度 |

点 **Import Camera Animation** 完成导入。

### 导入的内容

位置、旋转、焦距、场景帧率与分辨率、时间轴范围。

曲线按 Spirula 自己的算法还原：Bezier 手柄是算出来的，不是逐帧采样，所以关键帧仍停在原工程的时间点上，导入后可以直接编辑。

### 目录

    add-on/blender/spirula_cam_import/   扩展源码
    add-on/blender/spirula_cam_import-1.0.0.zip   同一份，打包好可直接安装

改完源码要重新打包时，压缩 `spirula_cam_import` 这个文件夹本身（manifest 在它的根目录）。

### 适配范围

- Blender **4.2 及以上**（用的是扩展包格式，4.1 及以前装不进去）
- 实测通过 **Blender 5.3**
- 4.2 / 4.3 未实测

### 还没做的

- 没导入模型或高斯泼溅，只导相机
- 鱼眼、等距、等距柱状投影没处理，会退化成透视
- 没导入镜头畸变
- 渲染设置里的其它项（背景、淡入淡出、转场、分镜）没导入
