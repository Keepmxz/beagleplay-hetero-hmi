# BeaglePlay M4F 运行 Zephyr 固件（remoteproc + RPMSG）完整排障文档

## 1. 环境

- 硬件：BeaglePlay（TI AM6254，Cortex-A53 ×4 + Cortex-M4F）
- 内核：`6.18.63-arm64-k3-r66.1-rt`
- Zephyr：`v4.4.0`
- SDK：`zephyr-sdk-1.0.1`
- 应用：`my_projects/beagleplay/hello_world`
- Board target：`beagleplay/am6254/m4`
- 固件部署路径：`/lib/firmware/am62-mcu-m4f0_0-fw`（ELF 格式，remoteproc 加载）
- 目标功能：M4F 侧创建 `rpmsg-tty` 端点，通过 RAM console（Linux `trace0`）输出日志，并向 Linux 的 `/dev/ttyRPMSG0` 发送消息

## 2. 最终目标状态

- `cat /sys/class/remoteproc/remoteproc0/state` 输出 `running`
- `sudo cat /sys/kernel/debug/remoteproc/remoteproc0/trace0` 能看到 Zephyr 的 `printk` 输出
- `sudo modprobe rpmsg_tty` 后出现 `/dev/ttyRPMSG0`
- Linux 向 `/dev/ttyRPMSG0` 写一条数据后，M4 开始回发 `Hello from M4! count=N`，Linux 侧可读到

## 3. 遇到的错误与排查过程（按时间顺序）

### 错误 1：`remoteproc0/trace0` 不存在

- 现象：`/sys/kernel/debug/remoteproc/remoteproc0/trace0` 不存在
- 原因：`trace0` 只有在固件 resource table 含 `RSC_TRACE` 条目时才会创建；初始构建产物中没有 `.resource_table` 段
- 结论：属正常现象，需要使能 `CONFIG_RAM_CONSOLE` 并生成 resource table

### 错误 2：`remoteproc remoteproc0: Boot failed: -22`（`-EINVAL`）

- 现象：
  ```
  remoteproc remoteproc0: Booting fw image am62-mcu-m4f0_0-fw, size 377816
  remoteproc remoteproc0: Boot failed: -22
  ```
  `state` 为 `offline`
- 原因：`CONFIG_OPENAMP_RSC_TABLE=y` 由 SoC Kconfig 自动 `select`，但只配置该符号不会生成 `.resource_table` 段，必须真正编译 `subsys/ipc/open-amp/resource_table.c`。而 `subsys/ipc/open-amp` 只有在 `CONFIG_OPENAMP=y` 可用时才参与编译，`CONFIG_OPENAMP` 又依赖 `ZEPHYR_OPEN_AMP_MODULE`（west manifest 包含 `open-amp` 模块）。初始 `.config` 里没有 `CONFIG_OPENAMP=y`，prj.conf 里写的 `CONFIG_OPENAMP=y` 被 Kconfig 忽略，导致 resource table 缺失，remoteproc 启动返回 `-EINVAL`
- 修复：见第 4.1、4.2 节（manifest 加入 `open-amp`/`libmetal`，拉取模块，配置 `prj.conf`）

### 错误 3：ELF 布局/入口/`RSC_TRACE` 地址疑问（排查确认项，非错误）

- 现象：需确认 ELF 加载地址、入口点、resource table 中 `RSC_TRACE` 的 `da` 与大小是否正确
- 排查结果：
  - ELF：入口 `0xee9`（等于 `__start`/`z_arm_reset`，实际地址 `0xee8`，入口带 Thumb 位），向量表在 `0x0` 的 `rom_start`，初始 SP `0x00032a10`（D-RAM 顶部内），复位向量同样为 `0xee9`
  - LOAD 段：`0x0`（代码/rodata）→ I-RAM；`0x30000`（data/sw_isr_table）与 `0x4dd8`（`.last_section`）→ D-RAM/I-RAM 范围内；`0x302c8`（bss+noinit，memsz `0x2748`）→ D-RAM；`0x9cc00000`（`.resource_table`）→ DDR
  - 这与 TI K3 M4F 驱动对 iram（`0x0`）/dram（`0x30000`）的映射一致，无需改链接基址
  - `.resource_table` 位于 `0x9cc00000`（board dts 的 `rsc_table: memory@9cc00000`，`RSC_TABLE` region 4KB）
  - resource table 解析：
    - 表头：`ver=1, num=2, reserved={0,0}`
    - `offset[0]=0x18`：`RSC_VDEV`（type=3, id=7 VIRTIO_ID_RPMSG, notifyid=0, dfeatures=1, num_of_vrings=2），`vring0{da=-1, align=16, num=8, notifyid=0}`、`vring1{da=-1, align=16, num=8, notifyid=1}`，与 `CONFIG_OPENAMP_RSC_TABLE_IPM_RX_ID=0 / TX_ID=1 / NUM_RPMSG_BUFF=8` 一致
    - `offset[1]=0x5c`：`RSC_TRACE`（type=2, `da=0x000308cc`, `len=0x00000800`(2048), `reserved=0`, name `"Zephyr_log"` 以 NUL 结尾）
    - 大小关系：`0x5c + 0x30 = 0x8c`，正好等于 `.resource_table` 段大小（140 字节）；`da` 等于符号 `ram_console_buf` 地址，`len` 等于 `CONFIG_RAM_CONSOLE_BUFFER_SIZE=2048`
  - RAT（`soc/ti/k3/am6x/m4/soc.c`）只重映射三块 local 窗口：`0x60000000→system 0x0`、`0xc0000000→system 0x20000000`、`0x70000000→system 0x40000000`，未命中区域硬件直通。因此日志缓冲区 `da=0x308cc`（M4 本地 D-RAM，`sram_dcode` 0x30000–0x40000 的 `.bss` 中）由 M4 本地总线直接访问，不经过 RAT；`0x9cc00000`（RSC 表）、`0x9cb00000`（ipc_shm）等 DDR 地址也不在 RAT 窗口内，M4 通过直通访问
- 结论：resource table 格式与内容正确，满足 Linux `rproc_handle_trace()` 的全部校验（`reserved==0`、`len>0`、`name` 有 NUL 结尾、`sizeof(fw_rsc_trace)=48 == avail`），不是 `-EINVAL` 的来源

### 错误 4：`M4: failed to create vdev`、`M4: create rpmsg vdev failed`、`M4: rpmsg_send failed: -2003`

- 现象（`trace0`）：
  ```
  *** Booting Zephyr OS build v4.4.0 ***
  M4: main start (rpmsg hello)
  M4: rpmsg mng thread start
  M4: failed to create vdev
  M4: create rpmsg vdev failed
  M4: endpoint bound addr=0x0, start hello
  M4: rpmsg_send failed: -2003
  ...（每条 1 秒刷屏）
  ```
- 原因 1（主要）：`CONFIG_HEAP_MEM_POOL_SIZE=0`。Zephyr 版 libmetal 在 `K_HEAP_MEM_POOL_SIZE <= 0` 时使用弱符号 `metal_zephyr_allocate_memory()`，直接返回 `NULL`（`modules/hal/libmetal/libmetal/lib/system/zephyr/alloc.c`）。`rproc_virtio_create_vdev()` 的第一步 `metal_allocate_memory(sizeof(*rpvdev))` 失败即返回 `NULL`，vdev 未创建，后续 `rpmsg_init_vdev()`、`rpmsg_create_ept()` 全部未执行。之后 `rpmsg_send()` 因 endpoint 无 `rdev` 返回 `-2003`（`RPMSG_ERR_PARAM`）
  - 反汇编佐证：`metal_zephyr_allocate_memory` 实现为 `movs r0,#0; bx lr`
- 原因 2（次要）：`hello_thread` 的等待条件错误。`tty_ept` 是零初始化静态变量，`.addr` 初值为 `0` 而不是 `RPMSG_ADDR_ANY`（`0xFFFFFFFF`），因此 `while (tty_ept.addr == RPMSG_ADDR_ANY)` 立即退出，打印出 `endpoint bound addr=0x0` 并开始刷屏发送失败
- 修复：
  - `prj.conf` 增加 `CONFIG_HEAP_MEM_POOL_SIZE=4096`（参考 upstream `openamp_rsc_table` 示例为 1024，这里给 4KB 余量；RAM 占用约 23%）
  - `main.c`：新增 `tty_ready_sem`，`tty_thread` 在 `rpmsg_create_ept()` 成功后 `k_sem_give()`；`hello_thread` 先等 `tty_ready_sem`，再等待 `tty_ept.dest_addr != RPMSG_ADDR_ANY`
- 修复后日志（已验证）：
  ```
  M4: main start (rpmsg hello)
  M4: rpmsg mng thread start
  M4: remote ready
  M4: rpmsg vdev ready
  M4: tty thread start
  M4: rpmsg-tty created addr=0x400
  ```
  且 Linux 侧 `sudo modprobe rpmsg_tty` 后出现 `/dev/ttyRPMSG0`

### 错误 5：`/dev/ttyRPMSG0` 存在但 `cat /dev/ttyRPMSG0` 没有打印

- 现象：M4 只输出到 `M4: rpmsg-tty created addr=0x400`，没有出现 `M4: endpoint bound ...`；Linux 侧 `cat /dev/ttyRPMSG0` 无输出
- 原因：**不是故障**，是 rpmsg 建链方向决定的：
  - M4 创建 `"rpmsg-tty"` 端点（`addr=0x400`）并发 NS 公告 → Linux 收到后创建 `rpmsg_device`，`rpmsg_tty` 驱动绑定，`/dev/ttyRPMSG0` 出现
  - 对于“远端发起创建”的通道，Linux 不会回发 NS 公告；M4 侧不知道 Linux 本地 endpoint 地址
  - OpenAMP 在收到 Linux 发来的第一条消息后才会执行 `ept->dest_addr = rp_hdr->src`（`open-amp/lib/rpmsg/rpmsg_virtio.c`），因此 `hello_thread` 一直卡在 `while (tty_ept.dest_addr == RPMSG_ADDR_ANY)`
  - 上游 `openamp_rsc_table` 的 `rpmsg-tty` 也是“Linux 先写、Zephyr 回”的 responder 模式
- 解决办法：在 Linux 上先向 `/dev/ttyRPMSG0` 写一条消息触发目的地址学习：
  ```sh
  cat /dev/ttyRPMSG0        # 终端 1：等待读取 M4 的 hello
  echo "ping" > /dev/ttyRPMSG0   # 终端 2：触发
  ```
  此时 `trace0` 应出现 `M4: recv: ping`、`M4: endpoint bound addr=0x400 dest=0x4xx, start hello`，随后终端 1 出现 `Hello from M4! count=0`…
- 可选方案：若希望 M4 只做 responder，可删除 `hello_thread` 的主动发送逻辑

### 其他排查确认（非错误）

- 设备树：BeaglePlay 需较新设备树支持 M4 remoteproc；dmesg 中 `k3-m4-rproc 5000000.m4fss: configured M4F for remoteproc mode` 正常，设备树链路没问题
- 之前 `cat /proc/device-tree/5000000.m4fss/memory-region` 失败是节点路径问题（节点可能挂在 `soc@0` 下），不代表属性缺失

## 4. 最终修复步骤

### 4.1 修改 manifest，加入 open-amp 模块

编辑 `E:\Zephyr\west-manifest\west.yml`，在 `name-allowlist` 中加入：

```yaml
          - libmetal
          - open-amp
          - littlefs
```

### 4.2 拉取 open-amp 模块

```powershell
cd E:\Zephyr
west update
```

若 GitHub 连接不稳定（`Recv failure: Connection was aborted`），可手动 clone 镜像后切到 manifest 指定 revision：

```powershell
git clone https://gitee.com/yccdesign/open-amp.git E:\Zephyr\external\modules\lib\open-amp
cd E:\Zephyr\external\modules\lib\open-amp
git checkout 5efe7974f9546582e99f5a842a816ea4b65f5227
```

注意：如果 `open-amp` 目录已存在（west 初始化出的占位空仓库），直接 clone 会生成嵌套目录 `open-amp\open-amp`，Zephyr 无法识别模块。应确保 `zephyr/module.yml` 直接位于 `E:\Zephyr\external\modules\lib\open-amp\zephyr\module.yml`。

### 4.3 配置 `prj.conf`（最终版）

`my_projects/beagleplay/hello_world/prj.conf`：

```conf
# OpenAMP resource table (required by Linux remoteproc)
CONFIG_OPENAMP=y
CONFIG_OPENAMP_RSC_TABLE=y
CONFIG_OPENAMP_RSC_TABLE_NUM_RPMSG_BUFF=8
CONFIG_OPENAMP_MASTER=n

# libmetal uses k_malloc() when CONFIG_HEAP_MEM_POOL_SIZE > 0;
# with 0 the weak metal_zephyr_allocate_memory() returns NULL and
# rproc_virtio_create_vdev() fails.
CONFIG_HEAP_MEM_POOL_SIZE=4096

# IPM mailbox transport (zephyr,ipc = &ipc0 in board DTS)
CONFIG_IPM=y

# Route console output to RAM console (appears in Linux trace0), not UART
CONFIG_UART_CONSOLE=n
CONFIG_RAM_CONSOLE=y
CONFIG_RAM_CONSOLE_BUFFER_SIZE=2048

# Minimal logging off - use printk directly
CONFIG_LOG=n
```

### 4.4 `src/main.c` 关键修改点

1. 新增就绪信号量：
   ```c
   static K_SEM_DEFINE(tty_ready_sem, 0, 1);
   ```
2. `tty_thread()` 在 `rpmsg_create_ept()` 成功后 `k_sem_give(&tty_ready_sem);`
3. `hello_thread()` 先等 `tty_ready_sem`，再等 `tty_ept.dest_addr != RPMSG_ADDR_ANY`，然后开始周期发送：
   ```c
   k_sem_take(&tty_ready_sem, K_FOREVER);
   while (tty_ept.dest_addr == RPMSG_ADDR_ANY) {
       k_sleep(K_MSEC(50));
   }
   printk("M4: endpoint bound addr=0x%x dest=0x%x, start hello\n",
          tty_ept.addr, tty_ept.dest_addr);
   ```

### 4.5 重新构建

PowerShell 中（先 cd 到项目目录）：

```powershell
cd E:\Zephyr\my_projects\beagleplay\hello_world
west build -b beagleplay/am6254/m4 -p always
```

构建输出应包含：

```
RSC_TABLE: 140 B / 4 KB
```

验证段与配置：

```powershell
Select-String -Path '.\.config' -Pattern '^CONFIG_OPENAMP=y','^CONFIG_HEAP_MEM_POOL_SIZE='
& 'E:\Zephyr\zephyr-sdk-1.0.1\gnu\arm-zephyr-eabi\bin\arm-zephyr-eabi-readelf.exe' -S 'build\zephyr\zephyr.elf' | Select-String -Pattern resource
& 'E:\Zephyr\zephyr-sdk-1.0.1\gnu\arm-zephyr-eabi\bin\arm-zephyr-eabi-readelf.exe' -h 'build\zephyr\zephyr.elf' | Select-String -Pattern 'Entry point'
```

期望：

```
[29] .resource_table   PROGBITS  9cc00000 004f14 00008c 00  WA  0   0  4
```

## 5. 部署与验证

### 5.1 上传固件

PowerShell：

```powershell
scp E:\Zephyr\my_projects\beagleplay\hello_world\build\zephyr\zephyr.elf kone@192.168.137.2:~/zephyr-new.elf
```

板子上：

```sh
sudo cp --remove-destination ~/zephyr-new.elf /lib/firmware/am62-mcu-m4f0_0-fw
sudo reboot
```

### 5.2 检查 remoteproc 状态与 RAM console

```sh
cat /sys/class/remoteproc/remoteproc0/state
sudo dmesg | grep -iE 'm4fss|remoteproc0'
sudo cat /sys/kernel/debug/remoteproc/remoteproc0/trace0
```

期望：

- `state` 为 `running`
- dmesg 出现 `remote processor 5000000.m4fss is now up`（或类似在线日志）
- `trace0` 出现：
  ```
  *** Booting Zephyr OS build v4.4.0 ***
  M4: main start (rpmsg hello)
  M4: rpmsg mng thread start
  M4: remote ready
  M4: rpmsg vdev ready
  M4: tty thread start
  M4: rpmsg-tty created addr=0x400
  ```

### 5.3 验证 rpmsg-tty 通信

```sh
sudo modprobe rpmsg_tty
ls -l /dev/ttyRPMSG*

# 终端 1：持续读取
cat /dev/ttyRPMSG0

# 终端 2：先触发目的地址学习
echo "ping" > /dev/ttyRPMSG0
```

期望：

- `trace0` 出现 `M4: recv: ping`、`M4: endpoint bound addr=0x400 dest=0x4xx, start hello`、`M4: sent: Hello from M4! count=N`
- 终端 1 开始输出 `Hello from M4! count=0`、`count=1`…

> 说明：M4 的 `printf` 走 RAM console（Linux `trace0`），不走串口；若改为 `CONFIG_UART_CONSOLE=y` 则输出到 board dts 中的 `zephyr,console = &main_uart5`（mikroBUS 引出的 MCU UART，115200，需 USB-TTL 接 mikroBUS TX/GND）。

## 6. 常见误操作与注意事项

1. `arm-zephyr-eabi-readelf` 不在 PATH 中，使用完整路径：
   ```powershell
   & 'E:\Zephyr\zephyr-sdk-1.0.1\gnu\arm-zephyr-eabi\bin\arm-zephyr-eabi-readelf.exe' -S 'build\zephyr\zephyr.elf'
   ```
2. PowerShell 中没有 `grep`，用 `Select-String -Pattern ...`
3. 不要将 `scp` 与 `west build` 两条命令粘在同一行
4. 手动 `echo stop > /sys/class/remoteproc/remoteproc0/state` 在 `offline` 状态下会报 I/O error，属正常；`echo start` 可手动触发加载
5. 板子上 `xxd` 未安装，可用 `od -A x -t x4 <file>` 查看二进制
6. OpenAMP 需要堆：只要用到 `rproc_virtio_create_vdev()`、`rpmsg_*` 等即必须保证 `CONFIG_HEAP_MEM_POOL_SIZE > 0`（例如 4096），否则 libmetal 弱分配函数直接返回 NULL，现象就是 `failed to create vdev`
7. 远端（M4）发起的 `rpmsg-tty` 通道，首次发送前必须等 Linux 先发一条消息（或由 Linux 端触发），否则 `dest_addr` 为 `RPMSG_ADDR_ANY`，`rpmsg_send` 会失败（`-2003`）

## 7. 回退方案（TI CCS 固件）

已确认 TI CCS 工具链生成的固件可正常运行（大小 111396 字节），必要时可备份/回退：

```sh
sudo cp /lib/firmware/am62-mcu-m4f0_0-fw /lib/firmware/am62-mcu-m4f0_0-fw.backup
sudo cp --remove-destination /lib/firmware/am62-mcu-m4f0_0-fw.ti-backup /lib/firmware/am62-mcu-m4f0_0-fw
sudo reboot
```

## 8. 后续可选改进

- 若 `trace0` 读异常（当前实测可读，无需处理）：可启用 `CONFIG_RAM_CONSOLE_BUFFER_SECTION` 加 `chosen zephyr,ram_console` 把 `ram_console_buf` 放到共享 DDR 区域
- 若需要 M4 无需 Linux 触发即可主动发送，可考虑改用 Linux 侧 `rpmsg_ctrl` 创建通道并回发 NS 公告（需另写 Linux 用户态程序），或保持“Linux 先写一次触发”的方案
- 若需串口输出用于早期调试，可临时切回 `CONFIG_UART_CONSOLE=y`（mikroBUS UART5，115200）
