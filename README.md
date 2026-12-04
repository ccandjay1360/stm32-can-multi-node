# STM32 CAN 多节点采集与显示网关

一个由三块 STM32 开发板组成的传感器系统。两块 F103 分别采集温湿度和 MPU6050 六轴数据，主动通过 **500 kbit/s 经典 CAN** 上报。F407 运行 FreeRTOS 和 LVGL，在触摸屏上显示读数、节点状态和历史记录，并通过实体按键向节点发送控制命令。

| 工程 | 硬件与职责 |
| --- | --- |
| [STM32F407ZGT6 网关](STM32F407ZGT6_HAL.code-workspace) | 正点原子探索者开发板。接收 CAN 帧，通过 ST7796U LCD 和 FT6336U 触摸屏显示温湿度、六轴数据与节点状态，使用 SPI NOR 保存 IMU 历史。 |
| [STM32F103ZET6 温湿度节点](nodes/STM32F103ZET6_TempHumidity/README.md) | 通过 RS485 / Modbus RTU 读取温湿度。默认每 3 秒采样，有效样本立即上报。支持查询和设置采样周期、控制节点 LED。 |
| [STM32F103C8T6 IMU 节点](nodes/STM32F103C8T6_IMU/README.md) | 通过 I²C 读取 MPU6050。默认每 500 ms 采样，按固定的 500 ms 上报节拍发送同序号的加速度和角速度帧。采样周期可调。 |

```mermaid
flowchart LR
    Env["RS485 温湿度传感器"] -->|Modbus RTU| F103ZE["F103ZET6 温湿度节点"]
    IMU["MPU6050"] -->|I²C| F103C8["F103C8T6 IMU 节点"]
    F103ZE <-->|CAN 样本、心跳与命令| F407["F407ZGT6 网关"]
    F103C8 <-->|CAN 样本、心跳与命令| F407
    F407 --> Screen["LVGL 触摸屏"]
    F407 --> Flash["SPI NOR 历史存储"]
```

## 构建与上电

### 工具与编译

使用 Windows、Python 3、VS Code 的 Embedded IDE（EIDE）扩展和 Keil ARM Compiler 5（AC5）。烧录使用 ST-Link / SWD。修改引脚或重新生成初始化代码时使用各工程自带的 `.ioc` 文件和 STM32CubeMX。

克隆仓库后，在 PowerShell 中运行以下命令。把 `$ac5` 改为包含 `bin\armcc.exe` 的本机 AC5 目录。

```powershell
git clone https://github.com/ccandjay1360/stm32-can-multi-node.git
Set-Location stm32-can-multi-node

python -m pip install -r scripts/requirements.txt
$ac5 = 'C:\Keil_v5\ARM\ARMCC'

python scripts/build_eide.py --project . --toolchain $ac5
python scripts/build_eide.py --project nodes\STM32F103ZET6_TempHumidity --toolchain $ac5
python scripts/build_eide.py --project nodes\STM32F103C8T6_IMU --toolchain $ac5
```

构建脚本从 VS Code 默认扩展目录查找 EIDE。如果 EIDE 装在自定义目录，给构建命令加上 `--extension` 并指定 EIDE 扩展安装目录。也可打开各工程的 `.code-workspace`，在 EIDE 中配置 Keil 和 AC5 后编译，或直接打开各工程 `MDK-ARM` 下的 `.uvprojx`。迁移工程与 CubeMX 同步步骤见 [独立工程使用说明](独立工程使用说明.md)。

| 板卡 | 生成的 HEX 文件（相对于仓库根目录） |
| --- | --- |
| F407ZGT6 网关 | `build/Debug/STM32F407ZGT6_HAL.hex` |
| F103ZET6 温湿度节点 | `nodes/STM32F103ZET6_TempHumidity/build/Debug/STM32F103ZET6_HAL.hex` |
| F103C8T6 IMU 节点 | `nodes/STM32F103C8T6_IMU/build/Debug/STM32F103C8T6_IMU.hex` |

### 接线与首次运行

| 接口 | 接线与参数 |
| --- | --- |
| 三板 CAN | MCU 的 PA11（CAN RX）和 PA12（CAN TX）分别接本板收发器的 RXD 和 TXD。三只收发器的 CANH 对 CANH、CANL 对 CANL，并连接参考地。只在总线两个物理端点各接一个 120 Ω 终端。 |
| 温湿度节点 RS485 | USART2 的 PA2（TX）、PA3（RX）接 RS485 收发器，PD7 控制收发方向。收发器的 A、B 接传感器对应端子。串口为 9600 8N1，从站地址 `0x01`，功能码 `0x03`，从 `0x0300` 起读两个寄存器。 |
| IMU 节点 I²C2 | PB10（SCL）、PB11（SDA），100 kHz，MPU6050 的 7 位地址为 `0x68`。核对模块的 AD0、供电和 I²C 上拉电平。 |
| 网关调试串口 | USART1，PA9（TX）、PA10（RX），115200 8N1。连接串口适配器时共地并匹配逻辑电平。 |

本项目使用的 TJA1050 和 MPU6050 **模块电源输入**为 5 V。请按实际模块规格确认供电、信号电平和上拉电压。LCD、触摸和 Flash 的详细接线见 [网关接线表](docs/项目结项说明.md#硬件与接线)。

1. 将对应的 HEX 分别烧录到三块板。接好 CAN 和两路传感器后上电。
2. 在网关的 `TEMP / RH` 和 `MPU6050` 页面确认节点显示 `ONLINE`，并分别检查温湿度是否刷新、移动 IMU 时六轴读数是否变化。`INFO` 页面可查看在线节点数。
3. 在网关上按 `KEY1` 单击查询温湿度采样周期，双击查询 IMU 采样周期。可同时在 USART1 的 `[TXN]` 日志中核对返回值与结果。
4. 在 `HISTORY → IMU LOG` 查看最近四条 IMU 历史。`TEMP LOG` 可查看 Flash 中已有的温湿度记录。当前温湿度主动上报只更新实时值。

## 通信与控制

三板使用标准 11 位 CAN ID。两个节点每 500 ms 发送心跳，网关用心跳判断在线，用样本更新时间判断数据是否过期。默认心跳超时为 2 秒。节点在线且传感器未报故障时，温湿度 9 秒或 IMU 3 秒没有新样本，界面会标记 `Stale sample`。

| 方向 | CAN ID | 用途 |
| --- | --- | --- |
| 温湿度节点 → 网关 | `0x101`、`0x201` | 心跳、温湿度样本 |
| IMU 节点 → 网关 | `0x102`、`0x302`、`0x402` | 心跳、加速度、角速度 |
| 网关 → 温湿度节点 / IMU 节点 | `0x01` / `0x02` | 控制命令 |
| 温湿度节点 / IMU 节点 → 网关 | `0x11` / `0x12` | 命令应答 |

| 网关按键 | 单击 | 双击 |
| --- | --- | --- |
| `KEY0` | 打开温湿度节点 LED | 关闭温湿度节点 LED |
| `KEY1` | 查询温湿度采样周期 | 查询 IMU 采样周期 |
| `KEY2` | 切换温湿度采样周期（1000 / 2000 / 3000 ms） | 切换 IMU 采样周期（100 / 200 / 500 ms） |

周期改动在节点重启后恢复默认值。IMU 的采样周期与 CAN 上报节拍独立。网关按样本序号配对加速度帧和角速度帧，凑齐后才更新六轴快照。命令载荷、应答匹配、超时和重试规则见 [CAN 报文说明](docs/项目结项说明.md#can-报文)。

## 测试与排查

在仓库根目录使用本机 GCC 运行主机回归。测试产物保存在 `build/` 下。

```powershell
python scripts/test_can_protocol.py
python scripts/test_measurement_flow.py
python scripts/test_history_store.py
python scripts/test_imu_history.py
python scripts/test_key_scan.py
```

这五组脚本覆盖 CAN 命令与应答、温湿度采集与上报、两类历史记录的读写与恢复，以及按键单击和双击判定。实板命令测试及 90 分钟运行记录见 [验证与测试](docs/验证与测试.md)。

| 现象 | 先检查 |
| --- | --- |
| 节点显示 `OFFLINE` | 确认对应节点在运行，检查收发器电源、共地、CANH/CANL、终端和 500 kbit/s 配置。 |
| 温湿度节点在线，读数仍不更新 | 检查 RS485 A/B、传感器从站地址、串口参数和寄存器地址。 |
| IMU 节点在线，六轴持续为零 | 检查 MPU6050 模块供电、I²C 上拉和传感器的原始寄存器读数。 |
| 实时读数正常，IMU 历史不可用 | 先查看串口日志区分 Flash 读失败和存储格式未知。屏幕上的历史初始化会擦除对应历史区。 |

具体排查过程见 [联调故障复盘](docs/项目结项与故障复盘.md)。

## 源码入口

- 网关任务与协议处理见 [app.c](App/Src/app.c) 和 [can_proto.c](App/Src/can_proto.c)，界面见 [ui_home.c](App/Src/ui_home.c)。
- 两个节点的采集与上报任务分别位于 [温湿度 app.c](nodes/STM32F103ZET6_TempHumidity/App/Src/app.c) 和 [IMU app.c](nodes/STM32F103C8T6_IMU/App/Src/app.c)。
- 各工程的 `Core/` 保存芯片初始化、中断和外设配置，`Drivers/` 保存 HAL 与 CMSIS。任务结构、Flash 地址和历史记录格式见 [项目结项说明](docs/项目结项说明.md)。

## 许可

本项目原创代码和文档采用 [MIT 许可证](LICENSE)。STM32 HAL、CMSIS、FreeRTOS、LVGL 和其他第三方组件沿用各自的许可与版权声明。ST 生成代码保留原始声明。LVGL 内置字体的许可见 [字体许可目录](Middlewares/Third_Party/LVGL/font_licenses)。
