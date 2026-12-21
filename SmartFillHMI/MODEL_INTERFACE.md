# 模型解析结果文件接口 v1

本接口把“项目—模型解析—任务—主界面”串成一条可回传的数据链路。主程序（SmartFillHMI）在发起模型解析时把当前项目、任务、模型文件和参数写成请求文件；外部“蜂窝板材点胶CAM系统”解析完成后把结果写到约定目录；主程序每 2 秒检查一次，校验项目/任务关联后自动更新孔位、路径、主界面和任务归档。

文件、变量、数据字段与调用关系的通用约定见 [DEVELOPMENT_STANDARDS.md](DEVELOPMENT_STANDARDS.md)。

本版本仍未接入真实设备与在线标定。结果中的坐标是**原图像素坐标**，原点为图像左上角，不能直接作为设备运动坐标。

## 关联模型

- **项目**：由稳定的 `projectId`（QUuid Id128，32 位十六进制）标识，随项目文件保存。项目还保存 `projectName`（可在“项目管理”直接填写）、当前 `modelFile` 和模型解析状态 `parse`。
- **任务**：项目内的作业实例，任务编号由报告窗口生成并保持只读。模型解析结果必须属于当前任务；结果回传不会更换任务编号，也不会清空报告草稿。
- **模型解析**：解析程序读取 `<数据目录>/model-exchange/requests/<projectId>.json`，把结果写到 `.../results/<projectId>.json`。请求和结果都携带 `projectId`、`task`、`board`，用于拒绝跨项目、跨任务的数据。
- **主界面**：顶部徽标和“作业信息”显示“当前项目 / 关联任务 / 模型文件 / 模型解析状态”；“项目管理”页显示同一份关联信息，并提供发起解析、导入结果、查看任务的入口。
- **任务管理**：任务列表按“任务编号 / 项目 / 板件编号 / 模型解析 / 结果来源”显示，模型解析列来自任务归档中的 `parse` 字段。

## 目录

默认数据目录为 Qt `AppLocalDataLocation`，也可用环境变量 `SMARTFILL_DATA_DIR` 指定。模型解析交换目录位于数据目录下：

```
<数据目录>/
  current-project.json              # 当前项目草稿（每 2 秒保存）
  task-<sha256(task)>.json          # 每个任务的历史归档
  results/                          # 设备结果（见 RESULT_INTERFACE.md）
  model-exchange/
    requests/<projectId>.json       # 主程序写入的解析请求
    results/<projectId>.json        # 解析程序写入的结果
    results/processed/              # 已接收的结果（自动归档）
    results/rejected/               # 未通过校验的结果（自动归档）
```

`processed/` 与 `rejected/` 只用于追溯，不会自动读取或删除，可按需清理。`requests/` 保留每个项目最后一次请求。

请求和结果都必须**先写临时文件，再原子重命名**为目标文件名，避免主程序读到半个文件。主程序额外要求结果文件的大小和修改时间在一个轮询周期（2 秒）内保持不变后才读取。

结果引用的图像必须先完整写好，再写入结果 JSON；主程序接收到结果时会重新打开该图像，图像缺失或无法解码时本次结果会被拒绝。

## 请求文件：`smartfill-model-request-v1`

```json
{
  "schema": "smartfill-model-request-v1",
  "projectId": "8f14e45fceea167a5a36dedd4bea2543",
  "projectName": "蜂窝板-01",
  "task": "20261212-141500-a1b2c3",
  "board": "B-2026-001",
  "modelFile": "D:/models/board-01.step",
  "imagePath": "D:/capture/board-01.png",
  "requestedAt": "2026-12-12T14:15:00",
  "resultPath": "<数据目录>/model-exchange/results/8f14e45fceea167a5a36dedd4bea2543.json",
  "parameters": { "...": "与项目 parameters 字段相同" }
}
```

- `modelFile`、`imagePath` 至少有一个非空，否则主程序只打开解析程序，不建立自动回传。
- `parameters` 是当前参数设置的完整副本，字段与项目文件 `parameters` 相同；解析程序可忽略不需要的字段。
- `resultPath` 是本项目结果应写入的绝对路径，等价于 `results/<projectId>.json`。
- 同一组关联字段还放在 `association` 对象中，便于解析程序整体读取；两处内容相同。
- 其余字段为字符串，长度不超过 100。

## 结果文件：`smartfill-model-result-v1`

结果同时兼容主程序已有的外部孔位数据接口（`imagePath`、`points`、`path`、`parameters`、`modelFile`）。

```json
{
  "schema": "smartfill-model-result-v1",
  "projectId": "8f14e45fceea167a5a36dedd4bea2543",
  "task": "20261212-141500-a1b2c3",
  "board": "B-2026-001",
  "modelFile": "D:/models/board-01.step",
  "producedAt": "2026-12-12T14:16:20",
  "imagePath": "D:/models/board-01-render.png",
  "points": [[120.5, 340.0], [180.0, 340.0]],
  "path": [[120.5, 340.0], [180.0, 340.0]],
  "parameters": { "...": "可选，按项目参数同名覆盖" }
}
```

必填与限制：

- `imagePath`：绝对路径，指向解析所用的板件图或渲染图。主程序会重新读取该图像，并按图像宽高校验点位。
- `points`、`path`：`[x, y]` 数组，最多 2000 个点；两数组点数必须相同，且是同一组孔位（顺序可不同）。坐标必须落在图像范围内。
- `projectId`、`task`、`board`：建议原样回传请求中的值，用于关联校验；旧版结果可省略。
- `producedAt`：ISO 8601 时间，可省略，省略时主程序用接收时间。
- 文件大小不超过 1 MB。

## 关联校验与生命周期

发起解析时：

1. 如果没有 `projectId`，先生成一个并写入项目文件。
2. 把旧的 `<projectId>.json` 结果移到 `rejected/`，确保不会被当作本次结果。
3. 写请求文件，状态置为 `requested`（“已发送解析请求，等待回传”），保存当前项目。
4. 启动外部解析程序（若已连接）。

收到结果时按顺序校验：JSON 与字段格式 → `projectId` 必须是当前项目 → `task` 必须是当前任务 → 已填写板件时 `board` 必须一致 → 图像可读、点位在图像范围内 → 应用孔位/路径/参数。全部通过后状态为 `imported`（“已回传 N 个孔位”），否则为 `failed` 并记录原因，结果文件移入 `rejected/`。

- 结果回传**不会**更换任务编号：解析属于当前项目的当前任务，只是为它准备孔位与路径。
- 切换项目或新建项目会清空 `projectId` 与解析状态；新建任务保留项目与已回传的孔位/路径。
- 重启后若状态仍为 `requested`，主程序继续等待同一项目的结果文件。
- 外部解析程序未接入或无法自动写结果时，可在“项目管理 → 导入解析结果”手动选择结果 JSON，校验规则相同。

## 与现有接口的关系

- 设备结果文件（`smartfill-result-v2`，埋件数量、重量、末态图片）仍按 [RESULT_INTERFACE.md](RESULT_INTERFACE.md) 单独处理。
- 进程内适配层仍可调用 `MainWindow::acceptExternalHoleResult()`；该入口在孔位变化时会新建任务。模型解析回传使用同一份数据格式，但保留当前任务，避免解析前填写的板件和报告草稿丢失。

## 解析程序侧接入步骤

1. 启动或切换项目时读取 `requests/` 下对应 `projectId` 的请求（也可监听目录变化）；窗口已打开时主程序不会重新传参，需要解析程序自己刷新请求。
2. 用请求中的 `modelFile`、`imagePath` 和 `parameters` 完成解析，并把用于定位孔位的图像导出为绝对路径。
3. 先写完图像，再按请求的 `projectId`、`task`、`board` 组装结果，写临时文件后原子重命名为 `resultPath`。
4. 主程序接收成功或失败后会把结果移入 `processed/` 或 `rejected/`；重复写入同一文件名会被当作新结果，因此只在解析完成时写一次。
5. 解析程序无法写文件时，由操作员在“项目管理 → 导入解析结果”手动选择 JSON。

## 测试

外部解析程序尚未按本接口写入结果时，可用 `tools/model_parse_demo/emit_result.py` 生成一份符合格式的结果，验证自动回传链路：

```powershell
$env:SMARTFILL_DATA_DIR = "C:\SmartFillData"
python tools/model_parse_demo/emit_result.py
```

脚本读取最新的请求、按请求中的图像生成规则网格点位，并原子写入结果文件。脚本只用于接口验证，不代表真实识别或路径规划。

`tools/model_parse_test/test.pro` 是交换模块的回归测试，用 Qt 5.14.2 构建后运行，需设置 `SMARTFILL_DATA_DIR` 指向一个可写目录。测试覆盖请求写入、结果解析、schema/点数/项目编号拒绝和结果归档。
