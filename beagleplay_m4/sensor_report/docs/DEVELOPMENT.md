# BeaglePlay M4 传感器采集与 RPMsg 上报 —— 开发与调试文档

> 工程路径：`E:/Zephyr/my_projects/beagleplay/sensor_report`
> Zephyr 版本：v4.4.0（`E:/Zephyr/external/zephyr`）
> 板卡：BeaglePlay（TI AM6254，Cortex-A53 Linux + Cortex-M4F MCU 域）
> 当前固件标识：`FW v5 [i2c_omap fix + rpmsg sensor]`

---

## 1. 概述

本工程在 BeaglePlay 的 M4F 核上运行 Zephyr，完成以下功能：

1. 每 2 秒通过 MCU 域 `I2C0` 采集 4 个传感器数据：
   - BME280/BMP280：温度、气压
   - SHT30（SHT3xD）：温度、湿度
   - OPT3001：环境光强
   - HDC1080：温度、湿度
2. 将每次采集结果格式化为 4 行文本，经 OpenAMP/RPMsg 发送到 Linux 的 `/dev/ttyRPMSG0`。
3. 同一份文本同时通过 `printk` 输出到 Zephyr RAM console，在 Linux 侧可经
   `/sys/kernel/debug/remoteproc/remoteproc0/trace0` 查看，便于调试。
4. 接收 Linux 侧经 `rpmsg-tty` 下发的消息并打印（保留自 hello_world 示例）。

当前资源占用（v5）：

| 区域 | 已用 | 大小 | 占比 |
|---|---|---|---|
| FLASH | 34584 B | 192 KB | 17.59% |
| RAM | 24116 B | 64 KB | 36.80% |
| RSC_TABLE | 140 B | 4 KB | 3.42% |

---

## 2. 硬件连接与地址空间

### 2.1 传感器与总线

所有传感器挂在 **MCU 域 I2C0**（设备树节点 `i2c0`，SoC 地址 `0x04900000`）。

| 传感器 | 7 位 I2C 地址 | 设备树节点 | Zephyr 驱动 | 备注 |
|---|---|---|---|---|
| BME280/BMP280 | `0x76` | `bme280` | `CONFIG_BME280=y` | 驱动兼容 BMP280（芯片 ID `0x58`）与 BME280（`0x60`） |
| SHT30-DIS | `0x44` | `sht3xd` | `CONFIG_SHT3XD=y` | 使用单次测量模式 |
| OPT3001 | `0x45` | `opt3001` | `CONFIG_OPT300X=y` | 芯片 ID 校验：厂商 `0x5449`、器件 `0x3001` |
| HDC1080 | `0x40` | `hdc1080`（`status = "disabled"`） | 无上游驱动，应用层直接 I2C 读写 | 见 §5.5 |

### 2.2 引脚复用（pinctrl）

| 信号 | 引脚 | MCU padcfg 偏移 | 复用 |
|---|---|---|---|
| MCU_I2C0_SCL | A8 | `0x0044` | `PIN_INPUT_PULLUP`, `MUX_MODE_0` |
| MCU_I2C0_SDA | D10 | `0x0048` | `PIN_INPUT_PULLUP`, `MUX_MODE_0` |

pinctrl 物理基址：`syscon@4080000` → `pinctrl@4000`，即 `0x04084000`。
在 `boards/beagleplay_am6254_m4.overlay` 中通过 `K3_PINMUX(0x0044, PIN_INPUT_PULLUP, MUX_MODE_0)` 描述，
由 `i2c_omap_init()` 中的 `pinctrl_apply_state()` 写入。

### 2.3 M4 地址空间与 RAT（**重要**）

AM62x 的 M4F 核并不直接映射 SoC 外设总线地址，而是通过 RAT（Region-based Address Translation）
把 SoC 地址翻译为 M4 本地地址。Zephyr 的配置在 `soc/ti/k3/am6x/m4/soc.c`：

| SoC 地址区间 | 大小 | M4 本地地址 | 说明 |
|---|---|---|---|
| `0x00000000` | 256 MB | `0x60000000` | MCU 域外设、padcfg、MCU SRAM 等 |
| `0x20000000` | 512 MB | `0xC0000000` | MAIN 域外设 |
| `0x40000000` | 256 MB | `0x70000000` | MAIN 域另一段地址空间 |

换算公式：`local = local_base + (system_addr - system_base)`。

因此本工程常用外设地址的实际 M4 本地地址：

| 外设 | SoC 地址 | M4 本地地址 |
|---|---|---|
| MCU_I2C0 | `0x04900000` | `0x64900000` |
| MCU padcfg | `0x04084000` | `0x64084000` |

**驱动如何自动完成翻译**：`i2c_omap` 驱动里使用 `DEVICE_MMIO_MAP(dev, K_MEM_CACHE_NONE)`，
该宏在 `CONFIG_EXTERNAL_ADDRESS_TRANSLATION=y` 下调用 `sys_mm_drv_page_phys_get()`，
由 `drivers/mm/mm_drv_ti_rat.c` 查 RAT 区域表得到本地地址并存入 `data->mmio_base`。
所以驱动内部读写的实际地址是 `0x64900000 + offset`，一切正常。

**应用层禁止直接解引用 SoC 地址**（如 `*(volatile uint32_t *)0x04900000`），
因为 M4 本地没有该地址的映射，会立即触发精确数据总线错误 BusFault
（`BFAR = 0x49000a4` 之类）。如必须访问，请使用 RAT 后的本地地址 `0x64000000/0x74000000` 区间，
或调用驱动/`sys_mm_drv_page_phys_get()`。

---

## 3. 软件结构与线程模型

### 3.1 目录结构

```
my_projects/beagleplay/sensor_report/
├── CMakeLists.txt
├── prj.conf
├── boards/
│   └── beagleplay_am6254_m4.overlay     # I2C0 引脚复用 + 4 个传感器子节点
├── src/
│   └── main.c                            # 全部应用逻辑（~512 行）
├── docs/
│   └── DEVELOPMENT.md                    # 本文档
└── build/
    └── zephyr/zephyr.elf                 # 构建产物
```

### 3.2 依赖的外部修改

| 文件 | 修改内容 |
|---|---|
| `external/zephyr/drivers/i2c/i2c_omap.c` | 修复 OMAP I2C 驱动 4.4.0 的三处传输缺陷（见 §5.1） |

其余使用原生 Zephyr 驱动：`bme280`、`sht3xd`、`opt300x`、`ram_console`、`openamp`、`ipm`。

### 3.3 线程模型

`main()` 创建 3 个协作式线程（`K_PRIO_COOP`，数值越大优先级越高）：

| 线程 | 优先级 | 栈大小（B） | 入口函数 | 职责 |
|---|---|---|---|---|
| rpmsg 管理线程 | `K_PRIO_COOP(8)` | 1536 | `rpmsg_mng_thread` | `platform_init()` → 创建 rpmsg vdev → 等待 Linux remote ready → vring 0/1 初始化 → `rpmsg_init_vdev()` → 循环 `receive_message()` |
| tty 线程 | `K_PRIO_COOP(7)` | 1536 | `tty_thread` | 创建名为 `rpmsg-tty` 的端点（自动分配地址 `0x400`），置 `tty_ept_ready = true`；接收 Linux 下发数据并 `printk("M4: recv: ...")` |
| 传感器线程 | `K_PRIO_COOP(5)` | 1536 | `sensor_thread` | 启动时执行一次 `DIAG` 诊断块；之后每 2 秒调用 `sensor_report_once()` |

线程间同步：

- `data_sem`（0/1）：IPM 回调 → 管理线程，表示邮箱收到 Linux 通知。
- `data_tty_sem`（0/1）：既用于管理线程通知 tty 线程“vdev 已就绪可以创建端点”，也用于 rpmsg 回调通知 tty 线程“收到一条数据”。

### 3.4 RPMsg 数据流

```
 Linux 用户态                      Kernel                        M4 (Zephyr)
 /dev/ttyRPMSG0 ──write──> rpmsg_tty ──rpmsg_send──> vring+IPM ──> IPM 中断 ──> platform_ipm_callback
                               ▲                                                    │ data_sem
                               │                                                    ▼
                          rpmsg_tty_cb <── vring <── rpmsg_send(&tty_ept, ...) <── sensor_thread(每2s)
                               │                          ▲
                               ▼                          │
                          /dev/ttyRPMSG0 读             sensor_report_once()
                                                          │
                                                          ▼
                                                 I2C0 → 4 个传感器
```

### 3.5 rpmsg 端点绑定与发送条件（**排障要点**）

- M4 侧 `rpmsg_create_ept(&tty_ept, rpdev, "rpmsg-tty", RPMSG_ADDR_ANY, RPMSG_ADDR_ANY, ...)`
  创建的端点只有**本地地址**（`tty_ept.addr = 0x400`），对端地址 `tty_ept.dest_addr` 初始为 `RPMSG_ADDR_ANY`。
- `dest_addr` 只有在以下情况才会被 openamp 写入有效值：
  1. M4 收到 Linux 发给 `0x400` 的消息（`rpmsg_virtio_rx_callback()` 中执行 `ept->dest_addr = rp_hdr->src`）；
  2. 收到 Linux 侧的名称服务（NS）通告且 name 与 `"rpmsg-tty"` 匹配。
- `rpmsg_send()` 在 `dest_addr == RPMSG_ADDR_ANY` 时直接返回错误，因此新固件在发送前判断：
  ```c
  bool bound = tty_ept_ready && (tty_ept.dest_addr != RPMSG_ADDR_ANY);
  ```
  未绑定时只打印到 trace0，不发送；绑定状态变化时打印一次
  `M4: rpmsg-tty bound (dest=0x...)`；发送失败打印 `M4: rpmsg_send failed: <rc>`。
- Linux 侧最可靠的触发方式：`echo "ping" > /dev/ttyRPMSG0`（会走 `rpmsg_tty_write → rpmsg_send`），
  M4 收到后即可完成绑定，trace0 中会出现 `M4: recv: ping`。
- 每次上报最大 384 字节，小于 rpmsg vring 单缓冲区大小（默认 512 字节），不会超长。

---

## 4. 设备树、配置与构建

### 4.1 `boards/beagleplay_am6254_m4.overlay`

- `&pinctrl` 定义 `mcu_i2c0_pins`（SCL/SDA）。
- `&i2c0`：`pinctrl-0`、`clock-frequency = <I2C_BITRATE_STANDARD>`（100 kHz）、`status = "okay"`。
- 挂 4 个子节点：`bme280@76`、`sht3xd@44`、`opt3001@45` 为 `okay`；
  `hdc1080@40` 为 `disabled`（仅用于 `DEVICE_DT_GET(DT_PARENT(...))` 取父总线句柄）。

### 4.2 `prj.conf` 关键配置

| 配置项 | 值 | 作用 |
|---|---|---|
| `CONFIG_OPENAMP` | y | OpenAMP 协议栈 |
| `CONFIG_OPENAMP_RSC_TABLE` | y | 生成资源表，供 Linux remoteproc 识别 |
| `CONFIG_OPENAMP_RSC_TABLE_NUM_RPMSG_BUFF` | 8 | rpmsg vring 缓冲数量 |
| `CONFIG_OPENAMP_MASTER` | n | M4 为从端（device 角色） |
| `CONFIG_HEAP_MEM_POOL_SIZE` | 8192 | libmetal 分配内存所需，0 会导致 vdev 创建失败 |
| `CONFIG_IPM` | y | 邮箱传输（设备树 chosen `zephyr,ipc`） |
| `CONFIG_UART_CONSOLE` | n、`CONFIG_RAM_CONSOLE` y、buffer 4096 | 控制台输出到 RAM，供 Linux `trace0` 查看 |
| `CONFIG_LOG` | n | 关闭 logging 子系统，统一用 `printk` |
| `CONFIG_CBPRINTF_FP_SUPPORT` | y | 支持 `printk/snprintf` 的 `%f` 浮点格式化 |
| `CONFIG_I2C` / `CONFIG_SENSOR` | y | I2C 与传感器框架 |
| `CONFIG_BME280` / `CONFIG_SHT3XD` / `CONFIG_OPT300X` | y | 三个上游传感器驱动 |
| `CONFIG_SHT3XD_SINGLE_SHOT_MODE` | y | SHT3x 改为单次测量（不使用周期模式 FETCH），见 §5.2 |
| `CONFIG_CRC` | y | SHT3x 驱动 CRC 校验所需 |
| `CONFIG_MAIN_STACK_SIZE` | 2048 | 主线程栈 |

### 4.3 构建

```powershell
cd E:\Zephyr
$env:ZEPHYR_BASE="E:\Zephyr\external\zephyr"
$env:ZEPHYR_TOOLCHAIN_VARIANT="zephyr"
$env:ZEPHYR_SDK_INSTALL_DIR="E:\Zephyr\zephyr-sdk-1.0.1"
& "E:\Zephyr\.venv\Scripts\west.exe" build -d E:\Zephyr\my_projects\beagleplay\sensor_report\build
```

产物：`build/zephyr/zephyr.elf`。交叉工具链位于
`E:\Zephyr\zephyr-sdk-1.0.1\gnu\arm-zephyr-eabi\bin\`（含 `arm-zephyr-eabi-objdump.exe`、
`arm-zephyr-eabi-addr2line.exe`、`arm-zephyr-eabi-nm.exe`）。

### 4.4 部署与运行

1. 将新 `zephyr.elf` 按原有方式部署到板端（remoteproc 固件位置），重启 M4（`remoteproc` stop/start 或重启板卡）。
2. 查看 M4 控制台（RAM console）：
   ```bash
   sudo cat /sys/kernel/debug/remoteproc/remoteproc0/trace0
   ```
   启动横幅应包含 `FW v5`。
3. 加载 rpmsg tty 并接收上报表：
   ```bash
   sudo modprobe rpmsg_tty
   ls -l /dev/ttyRPMSG*
   echo "ping" > /dev/ttyRPMSG0      # 触发 M4 侧 dest_addr 绑定
   sudo timeout 8 cat /dev/ttyRPMSG0
   ```
4. 再次查看 trace0 中的 rpmsg 记录（4KB 环形缓冲，约 35 秒会被传感器输出冲掉）：
   ```bash
   sudo cat /sys/kernel/debug/remoteproc/remoteproc0/trace0 | strings | \
     grep -a -E "M4:|FW v5|DIAG|bound|recv|rpmsg_send"
   ```

---

## 5. 驱动与关键实现

### 5.1 OMAP I2C 驱动修复（`external/zephyr/drivers/i2c/i2c_omap.c`）

Zephyr 4.4.0 自带的 `i2c_omap` 存在 3 个缺陷（上游在后续提交 `7eb1cf2`、`19c469c` 中修复）：

| 缺陷（4.4.0 原状） | 后果 | 修复 |
|---|---|---|
| `i2c_omap_resize_fifo()` 把 `size` 直接写入 `BUF` 阈值字段，而硬件按 `threshold-1` 编码；且用 `BUF &= RXFIF_CLR` / `BUF &= TXFIF_CLR` 清掉了另一方向阈值字段 | TX 阈值被设为 `len+1`，`BUFSTAT` 返回的字节数比剩余长度多 1，驱动多发 1 个越界字节；RX 阈值同理偏大 | 用掩码读-改-写 `BUF`，阈值 `CLAMP(size, 1, fifo_size)` 并以 `threshold-1` 编码 |
| `i2c_omap_transfer_message_ll()` 未把 `BUFSTAT` 取出的字节数截断到剩余 `current_msg.len` | 写事务实际发送 `len+1` 字节（多出的字节来自缓冲区外内存）；读方向可能越界 | RX/TX 两处均截断到 `current_msg.len` |
| `i2c_omap_transmit_receive_data()` 未把推进后的 `buf_ptr` 写回 `current_msg.buf` | 消息跨多个 FIFO 事件传输时重复覆盖缓冲区头部 | 循环末尾 `data->current_msg.buf = buf_ptr;` |

另外在 `i2c_omap_init()` 中从 `BUFSTAT[15:14]`（`FIFODEPTH`）探测 FIFO 深度存入 `data->fifo_size`，
供阈值计算使用；`resize_fifo()` 入参使用 `(uint8_t)MIN(msg->len, 255U)`。

**现象对照（修复前）**：

| 传感器 | 现象 | 机理 |
|---|---|---|
| OPT3001 | 读出 `147456.00 lux`，等于 CONFIG 值 `0xCE10` 按公式换算的结果 | 读 RESULT(reg `0x00`) 的指针写多出 1 字节，OPT3001 写数据字节后寄存器指针自增到 `0x01`，后续读返回 CONFIG |
| SHT3x | `fetch err -5`（-EIO） | `0xE000` 命令后多出字节，命令/CRC 失败 |
| HDC1080 | `temp read failed` | 写指针 `0x00` 后多出字节，被当作不完整配置写入，事务失败 |
| BME280/BMP280 | 看似正常 | 多出的字节写到只读或相邻寄存器，未影响读数 |

**修复后**验证（固件内诊断）：

```
DIAG opt3001 reg00 rc=0 val=0x0001     # RESULT = 0x0001（0.01 lux）
DIAG opt3001 reg01 rc=0 val=0xce10     # CONFIG，连续模式（0xC810 | 0x600）
DIAG hdc1080 cfg  rc=0 val=0x6640
DIAG sht3x status rc=0 val=0020 crc=07 # CRC 正确
```

### 5.2 SHT3x：周期模式 FETCH 被 NACK → 单次测量模式

- 4.4.0 默认 `CONFIG_SHT3XD_PERIODIC_MODE=y`（配置为 1 mps、高重复性，命令 `0x2130`）。
- 修复 I2C 驱动后，状态寄存器（`0xF32D`，2 字节写 + 3 字节读）读取正常、CRC 正确，
  但周期模式 FETCH `0xE000`（2 字节写 + 6 字节读）返回 `-35`（`-ENOMSG`，即 NACK）。
- 本应用每 2 秒才采集一次，不需要传感器持续测量，故在 `prj.conf` 中改为：
  ```
  CONFIG_SHT3XD_SINGLE_SHOT_MODE=y
  ```
- 单次模式流程（`sht3xd_sample_fetch()`）：写命令 `0x2400`（高重复性单次测量）→
  睡眠 15 ms → `i2c_read_dt()` 读 6 字节（温度 2 字节 + CRC1 + 湿度 2 字节 + CRC2）→
  校验 CRC、换算：`T = -45 + 175 * S_T / 65535`，`RH = 100 * S_RH / 65535`。
- 驱动 init 只写 `CLEAR_STATUS(0x3041)`，不再写周期测量命令。
- 注意：状态寄存器 `0x0020` 的 bit5 为“Reset detected”，上电后为 1 属正常。

### 5.3 OPT3001（`opt300x` 驱动）

- 寄存器：`0x00` RESULT（只读，16 位），`0x01` CONFIG（复位值 `0xC810`）；
  驱动初始化校验厂商 ID `0x7E = 0x5449`、器件 ID `0x7F = 0x3001`，
  并把 CONFIG 的转换模式位（bits 10:9）设为连续转换 `0x600`，得到 `0xCE10`。
- 光强换算：`E[mLux] = 0.01 * 2^(RESULT[15:12]) * RESULT[11:0]`，驱动输出 lux。
- 正常读数示例：`light=1.08 lux`。

### 5.4 BMP280/BME280

- `bme280` 驱动通过读取芯片 ID 区分 BME280（`0x60`）与 BMP280（`0x58`），本板为 BMP280。
- 初始化：读 ID → 软复位 → 等待 → 读补偿系数（26 字节）→ 写 `CTRL_HUM`、`CTRL_MEAS` 配置。
- 输出：`temp=27.04 C press=102.11 kPa`。

### 5.5 HDC1080（应用层直接 I2C 读写，`src/main.c`）

- Zephyr 无上游驱动，设备树节点 `disabled`，代码只取父节点作为 I2C 总线：
  ```c
  static const struct i2c_dt_spec hdc1080_spec = {
      .bus = DEVICE_DT_GET(DT_PARENT(DT_NODELABEL(hdc1080))),
      .addr = 0x40,
  };
  ```
- 寄存器：`0x00` 温度、`0x01` 湿度、`0x02` 配置。
- 读取流程 `hdc1080_read()`：
  1. `i2c_write_dt(&spec, &reg, 1)` 写寄存器指针（同时触发一次转换）；
  2. `k_sleep(K_MSEC(20))` 等待 14 位转换完成；
  3. `i2c_read_dt(&spec, buf, 2)` 读 2 字节。
- 换算：
  - `T(°C) = raw * 165.0 / 65536.0 - 40.0`（14 位）
  - `RH(%) = raw * 100.0 / 65536.0`（14 位）
- 输出：`temp=26.50 C hum=36.96 %RH`。

### 5.6 应用层报告生成与发送（`src/main.c`）

- `report_appendf()`：`vsnprintf` 追加到静态缓冲区 `report_buf[384]`（静态存储，不占线程栈）。
- `sensor_report_once()` 依次采集 4 个传感器，每路输出一行（失败输出 `fetch err %d` / `device not ready`
  / `temp read failed` 等），最后：
  1. `printk("%s", report_buf)` 输出到 RAM console；
  2. 若 rpmsg 端点已绑定，`rpmsg_send(&tty_ept, report_buf, report_len)`；
  3. 绑定状态变化或发送失败时打印诊断信息。
- 上报示例（`/dev/ttyRPMSG0` 或 trace0）：
  ```
  SENSOR bmp280(0x76): temp=27.04 C press=102.11 kPa
  SENSOR sht30(0x44): temp=26.57 C hum=34.14 %RH
  SENSOR opt3001(0x45): light=1.08 lux
  SENSOR hdc1080(0x40): temp=26.50 C hum=36.96 %RH
  ```
- 注意：`rvdev` 的 rpmsg 缓冲区内容直接位于共享内存中；本实现通过 `report_buf` 拼接后单次发送，
  每 2 秒一组，不会超过 vring 单缓冲 512 字节。

### 5.7 固件启动时的诊断块（`sensor_thread()` 开头，可后期移除）

每次启动在首轮采集前执行一次，输出到 trace0：

| 诊断项 | 含义 |
|---|---|
| `DIAG i2c0 ready=1` | I2C0 设备是否初始化成功 |
| `DIAG probe 0x76/0x44/0x45/0x40 -> rc=0` | 4 个地址各做 1 字节读探测（验证 ACK） |
| `DIAG ready: bme280=? sht3xd=? opt3001=?` | 三个设备 `device_is_ready()` 状态 |
| `DIAG opt3001 reg00/reg01` | 直接读写 RESULT / CONFIG 原始值 |
| `DIAG sht3x status` | 读状态寄存器 `0xF32D`（含 CRC 字节） |
| `DIAG sht3x oneshot wr/rd` | 写 `0x2400`、等待 20ms、读 6 字节并打印原始值 |
| `DIAG hdc1080 cfg` | 读配置寄存器 `0x02` |

---

## 6. 调试与故障排查

### 6.1 常用工具命令

```powershell
# 地址 → 函数 / 源码行
arm-zephyr-eabi-addr2line.exe -f -i -e zephyr.elf 0x1152

# 反汇编指定地址区间
arm-zephyr-eabi-objdump.exe -d --start-address=0x1100 --stop-address=0x1180 zephyr.elf

# 列出符号
arm-zephyr-eabi-nm.exe -n -C zephyr.elf | Select-String "i2c_omap|sensor_thread"
```

### 6.2 RAM console（trace0）注意事项

- `CONFIG_RAM_CONSOLE_BUFFER_SIZE=4096`，实现为环形缓冲（`drivers/console/ram_console.c`）。
- 每 2 秒输出约 200 字节（4 行传感器数据），约 35~40 秒即被新内容覆盖一轮。
- 查看 `trace0` 时若看到行首/行中截断（如 `NSOR hdc1080...`），是环形回绕的正常现象，不是内存问题。
- 启动诊断（`DIAG ...`、`M4: rpmsg-tty bound` 等）只出现一次，若不及时查看会被传感器输出冲掉；
  可在确认系统正常后，将 `printk("%s", report_buf)` 改为限频或删除以减少刷屏。

### 6.3 已解决故障案例汇总

#### 案例 A：最初 `0xff0–0x1060` 地址的 BusFault / 固件无法启动

- 定位：`addr2line` 显示 `0xff0–0x1014` 为 `__udivmoddi4`，`0x1018+` 为 `sensor_thread`；
  其中 `0x103a`、`0x1042`、`0x104c` 等是原始寄存器诊断代码 `ldr`。
- 根因：应用直接解引用 SoC 地址 `0x04900000`（MCU_I2C0），未经过 M4 的 RAT 翻译，
  精确总线错误触发 HardFault。另一处 `0x04084000`（padcfg）同理需翻译到 `0x64084000`。
- 处理：删除原始地址解引用，改用 `device_is_ready()` / I2C API。
- 经验：M4 上任何外设裸访问都必须使用 RAT 本地地址或驱动 API。

#### 案例 B：传感器读数错误或失败（`147456.00 lux`、`err -5`、`temp read failed`）

- 根因：`i2c_omap` 4.4.0 驱动多发 1 个字节（见 §5.1）。
- 证据：OPT3001 返回 `0xCE10` 恰为刚写入的 CONFIG 值；SHT3x/HDC1080 均为写指针/命令后多字节导致的 NACK 或 CRC 错误。
- 处理：给 `i2c_omap.c` 打三处补丁；SHT3x 改用单次测量模式。
- 验证：4 个传感器均输出合理数值且 2 秒稳定刷新。

#### 案例 C：`/dev/ttyRPMSG0` 收不到数据

- 原因 1（v4）：`DIAG` 块中裸读 `0x04900000` 引发 BusFault，M4 在首轮采集前即挂死，之后报文不可能发出。
  `BFAR Address: 0x49000a4` 即读取 `I2C_CON`（`0x04900000 + 0xA4`）所致。
- 原因 2：M4 侧 rpmsg 端点的 `dest_addr` 未绑定（`RPMSG_ADDR_ANY`）时 `rpmsg_send()` 不会发出数据。
  必须先由 Linux 侧发送一次数据（`echo "ping" > /dev/ttyRPMSG0`）触发绑定。
- 排查锚点（trace0 中搜索）：
  - `M4: rpmsg-tty created addr=0x400`：端点创建成功；
  - `M4: recv: ping`：Linux→M4 通路正常，`dest_addr` 已设置；
  - `M4: rpmsg-tty bound (dest=0x...)`：M4 已具备发送条件；
  - `M4: rpmsg_send failed: <rc>`：发送失败，`rc` 为 openamp 错误码；
  - `M4: ns cb name=... src=0x...`：收到未匹配的 NS 通告（用于观察 Linux 侧名称服务行为）。

### 6.4 常见错误码

| 返回值 | 宏 | 来源/含义 |
|---|---|---|
| `-5` | `-EIO` | 传感器读/CRC 失败（如 SHT3x 驱动把底层失败统一包装成 `-EIO`）或 I2C ROVR/XUDF |
| `-35` | `-ENOMSG` | OMAP I2C 驱动收到 NACK（`i2c_omap_transfer_message()` 的 NACK 分支） |
| `-110` | `-ETIMEDOUT` | I2C 总线忙超时或传输超时 |
| `-16` | `-EBUSY` | 设备未就绪被访问 |

### 6.5 排障检查清单

1. `trace0` 是否出现 `FW v5` 横幅？没有则烧录的不是新固件（或时间戳早于构建时间）。
2. `DIAG i2c0 ready=1` 且 4 个 `probe rc=0`？否则检查接线、`pinctrl`、地址。
3. 是否出现 `DIAG sht3x oneshot wr=0 rd=0` 且 raw 数据 CRC 正确？验证 SHT3x 总线通路。
4. 传感器行是否周期刷新？验证 `sensor_thread` 存活。
5. `modprobe rpmsg_tty` 后 `/dev/ttyRPMSG0` 是否存在？否则 M4 的 NS 通告未到达（检查 `M4: rpmsg-tty created` 与 IPM 中断）。
6. `echo ping > /dev/ttyRPMSG0` 后 trace0 是否出现 `M4: recv: ping`？没有则 Linux→M4 方向中断/vring 异常。
7. 出现 `M4: rpmsg-tty bound` 且无 `rpmsg_send failed` 后，再 `cat /dev/ttyRPMSG0` 应能看到 4 行 `SENSOR ...`。

---

## 7. 已知问题与后续建议

1. **清理诊断代码**：`sensor_thread()` 开头的 `DIAG` 块仅用于 bring-up，量产固件可删除或加宏开关；
   届时去掉版本横幅中的 `v5` 字样。
2. **trace0 刷屏**：当前每 2 秒 `printk` 4 行，会快速冲刷 RAM console。
   建议改为只输出到 rpmsg，或每 N 轮打印一次摘要；调试期保留。
3. **rpmsg 绑定依赖 Linux 先发消息**：`dest_addr` 需由 Linux 侧触发；
   若希望上电即可主动上报，可考虑在 Linux 侧 udev/服务中打开 `/dev/ttyRPMSG0` 并发送任意字节，
   或改用可预先约定对端地址的通信方式（如固定 Linux 端点地址 / 自定义 rpmsg 服务协议）。
4. **注释过时**：`src/main.c` 文件头注释写的是 `main_i2c1 (Grove connector)`，
   实际为 MCU 域 `i2c0`（`0x04900000`），建议后续同步修正。
5. **传感器采集周期与 SHT3x 单次耗时可优化**：当前每轮 4 个传感器 + HDC1080 两次 20 ms 等待，
   整轮约 50~80 ms；如需更快可以合并等待或降低 HDC1080 等待至转换完成。
6. **数据格式**：当前为人类可读文本行；若 Linux 侧需要程序解析，可考虑改为 JSON 或定长二进制，并约定协议版本。

---

## 8. 修改文件与参考资料

| 文件 | 说明 |
|---|---|
| `src/main.c` | 应用主逻辑：线程、I2C 传感器封装、报告拼接、openamp 初始化与 rpmsg-tty、诊断块 |
| `prj.conf` | Kconfig 配置（含 `CONFIG_SHT3XD_SINGLE_SHOT_MODE=y`） |
| `boards/beagleplay_am6254_m4.overlay` | I2C0 pinctrl 与传感器节点 |
| `external/zephyr/drivers/i2c/i2c_omap.c` | I2C 驱动修复（FIFO 阈值编码/掩码 RMW、`current_msg.len` 截断、`current_msg.buf` 回写、FIFO 深度探测） |
| `external/zephyr/soc/ti/k3/am6x/m4/soc.c` | RAT 区域配置（`0x00000000→0x60000000` 等） |
| `external/zephyr/drivers/mm/mm_drv_ti_rat.c`、`include/zephyr/drivers/mm/rat.h` | RAT 驱动与 `sys_mm_drv_page_phys_get()` 实现 |
| `external/zephyr/drivers/console/ram_console.c` | RAM console 环形缓冲实现 |
| `external/zephyr/drivers/sensor/sensirion/sht3xd/sht3xd.c` | SHT3x 周期/单次测量实现与命令表 |
| `external/zephyr/drivers/sensor/ti/opt300x/opt300x.c` | OPT3001 驱动（ID 校验、CONFIG 配置、光照换算） |
| `external/zephyr/drivers/sensor/bosch/bme280/` | BME280/BMP280 驱动 |
| `external/modules/lib/open-amp/open-amp/lib/rpmsg/` | OpenAMP rpmsg 核心（`rpmsg_send`、`dest_addr` 绑定逻辑） |
| 上游参考提交 | `7eb1cf213340`（FIFO 字节数/长度修正）、`19c469c492b2`（status 处理与事件状态修复） |
| 构建产物 | `build/zephyr/zephyr.elf` |

---

## 9. 快速命令速查

```bash
# M4 控制台
sudo cat /sys/kernel/debug/remoteproc/remoteproc0/trace0

# 重新加载 rpmsg_tty 并收数据
sudo rmmod rpmsg_tty 2>/dev/null; sudo modprobe rpmsg_tty
echo "ping" > /dev/ttyRPMSG0
sudo timeout 8 cat /dev/ttyRPMSG0

# 只看 trace0 中与 rpmsg / 版本相关的行
sudo cat /sys/kernel/debug/remoteproc/remoteproc0/trace0 | strings | \
  grep -a -E "M4:|FW v5|DIAG|bound|recv|rpmsg_send"
```
