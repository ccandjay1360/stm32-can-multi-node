# STM32 CAN 多节点采集与显示网关

两块 STM32F103 节点通过 500 kbit/s 经典 CAN 向 STM32F407 网关主动上报温湿度和 MPU6050 六轴数据。网关判断节点在线状态，在 LVGL 触摸屏上显示实时数据和历史记录，并通过按键控制节点 LED、查询和设置采样周期。

| 工程 | 位置 | 采集与显示 |
| --- | --- | --- |
| F407 网关 | 本仓库根目录 | ST7796U 显示、FT6336U 触摸、SPI NOR 历史存储 |
| F103 温湿度节点 | [节点工程](nodes/STM32F103ZET6_TempHumidity/README.md) | RS485 / Modbus RTU |
| F103C8T6 IMU 节点 | [节点工程](nodes/STM32F103C8T6_IMU/README.md) | I²C2 / MPU6050 |

## 构建与上电

在 Windows 安装 Python 3、VS Code EIDE 和 Keil ARM Compiler 5。从仓库根目录运行以下命令。如果 AC5 安装在其他位置，在每条构建命令后加 `--toolchain` 和 AC5 安装目录。

```powershell
python -m pip install -r scripts/requirements.txt
python scripts/build_eide.py --project .
python scripts/build_eide.py --project nodes\STM32F103ZET6_TempHumidity
python scripts/build_eide.py --project nodes\STM32F103C8T6_IMU
```

也可在 VS Code 打开各工程的 `.code-workspace`，并在 EIDE 设置中选择本机的 Keil 和 AC5 安装目录。迁移工程或重新生成 CubeMX 代码时，参阅 [独立工程使用说明](独立工程使用说明.md)。

1. 从各自工程的 `build/Debug/` 烧录与板卡对应的 HEX。F407、温湿度和 IMU 的文件名分别为 `STM32F407ZGT6_HAL.hex`、`STM32F103ZET6_HAL.hex` 和 `STM32F103C8T6_IMU.hex`。
2. 各板通过 CAN 收发器连接 `CANH`、`CANL` 和参考地。主干两个物理端点各接 `120 Ω` 终端，网关板载外设及节点引脚见 [接线表](docs/项目结项说明.md#硬件与接线)。
3. 上电后打开网关 USART1（115200、8N1），等待两路心跳，在 `STATUS` 页面确认实时读数。`HISTORY` 的 `TEMP LOG` 浏览已有温湿度记录，`IMU LOG` 显示最近四条 IMU 历史。

## 文档

| 要查的内容 | 入口 |
| --- | --- |
| 引脚、任务、CAN 帧、按键和 Flash 布局 | [项目结项说明](docs/项目结项说明.md) |
| 主机测试命令和实板结果 | [验证与测试](docs/验证与测试.md) |
| 节点不上线、六轴全零、黑屏和历史不可用 | [联调故障复盘](docs/项目结项与故障复盘.md) |

## 许可

本项目原创代码和文档采用 [MIT 许可证](LICENSE)。STM32 HAL、CMSIS、FreeRTOS、LVGL 和其他第三方组件沿用各自的许可与版权声明。ST 生成代码保留原始声明。LVGL 内置字体的许可见 [字体许可目录](Middlewares/Third_Party/LVGL/font_licenses)。
