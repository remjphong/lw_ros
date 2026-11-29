# RobotOS trên Cortex-M3/QEMU

## Thiết kế và tiêu chí kiểm thử

RobotOS dùng C11 freestanding và bộ lập lịch ưu tiên cố định. Sensor tạo mẫu nguyên theo lịch tuyệt đối mỗi 20 ms ở ưu tiên 3. Controller ở ưu tiên 2 nhận bản sao gói `{seq, value}`, tính `clamp(3 × value + 7, -80, 80)` và gửi qua FIFO thứ hai. Motor ở ưu tiên 1 kiểm sequence, đối chiếu lệnh với bảng đáp án đã tính riêng và cập nhật snapshot dưới mutex. Controller kiểm cả dữ liệu đầu vào để phát hiện lỗi dù hai đầu vào khác nhau có thể cho cùng lệnh đã bão hòa. Queue truyền theo giá trị và task ngủ khi thử lại. Mỗi task có stack riêng, lưu và khôi phục context qua lần chuyển task. Kiểm biên và high-water dựa vào canary và mẫu điền stack của kernel.

| Kịch bản | Điều kiện kiểm thử |
|---|---|
| `demo` | 10 mẫu, mỗi mẫu phải có đủ RELEASE, SAMPLE, APPLY và DONE đúng thứ tự, đúng sequence và đúng giá trị motor. |
| `preempt` | High ngủ đến một tick định trước. Low tính liên tục trong cửa sổ 20 ms guest, không gọi yield, sleep hay IPC trong vòng tính. Trace phải có LOW_BEGIN → READY(high) → RUN(high) → HIGH_RAN → RUN(low) → LOW_END. |
| `ipc` | FIFO giữ đúng thứ tự khi đầu đọc/ghi quay vòng, giữ bản sao sau ghi đè nguồn, và từ chối full/empty đúng quy ước. Waiter thử unlock sai owner và thử lock khi owner giữ khóa. Owner phải chạy lại, ghi giá trị cuối rồi mở khóa trước khi waiter vào. |
| `load` | Cùng 10 mẫu và cửa sổ 220 ms như demo. Thêm task ưu tiên 4 chạy bận khoảng 2 tick mỗi chu kỳ 10 tick. |
| `stress` | Cùng workload pipeline như demo và load. Task ưu tiên 4 chạy bận khoảng 6 tick mỗi chu kỳ 10 tick. Log ghi số sample, số apply và số gói chưa apply khi chốt. |

Firmware ghi trace vào ring tĩnh 1.536 bản ghi, báo số bản ghi đã ghi đè và đóng băng ring trước khi xuất CSV qua UART. Logger an toàn với ISR qua critical section lưu/khôi phục PRIMASK. Harness từ chối process timeout, mã thoát khác 0, FAIL, marker thiếu hoặc lặp, số hàng sai, lỗi stack, trace mất dữ liệu và trace vi phạm điều kiện scenario.

## Cách đo sáu chỉ số

| Chỉ số | Phép tính và số mẫu |
|---|---|
| 1. Thời gian đổi ngữ cảnh | `SWITCH_END − SWITCH_BEGIN` (µs). `n` là số cặp PendSV đầy đủ trong cửa sổ. Hai marker bao phần lưu r4–r11, và chọn task. Phần khôi phục r4–r11, cập nhật PSP, prologue/epilogue và hardware exception entry/return nằm ngoài phép đo. |
| 2. Dispatch latency | `RUN − READY` (µs), ghép theo ID của cùng lần chuyển sang ready. `n` là số lần ready và dispatch cùng nằm trong cửa sổ. Marker RUN nằm trong scheduler, nên chỉ số kết thúc trước khi thread chạy lệnh đầu tiên. |
| 3. Jitter thực thi | Theo từng sequence, cộng giao của các lát task chạy với ba khoảng STAGE_BEGIN → STAGE_END của sensor, controller và motor cho ra thời gian thực thi (µs). Ghi min/median/max, độ rộng max − min và `n` job. Lát chạy bắt đầu tại SWITCH_END và kết thúc ở SWITCH_BEGIN tiếp theo. Phạm vi bỏ qua poll trước khi nhận thành công và có thể bao chi phí ISR chen vào lát task. Release jitter phụ là `RELEASE − (mốc lịch + seq × 20.000 µs)` có dấu. Sau khi quan sát kernel tick tăng một đơn vị, làm tròn timestamp xuống ranh giới mili giây theo epoch của timebase platform và cộng độ lệch lịch tuyệt đối. Log ghi khoảng cách giữa hai lần lấy mẫu kẹp lần quan sát tick đổi. Cách đặt mốc này dựa vào epoch SysTick của platform và áp dụng cho phiên chạy ngắn từ boot. |
| 4. CPU load | `100 × (1 − idle_us / window_us)` (%). Cắt các khoảng IDLE_IN → IDLE_OUT theo cửa sổ và trừ phần giao với PendSV để tính kernel switch là bận. `n` là số cửa sổ. IRQ chen lúc idle nằm trong phần idle vì trace không có marker riêng cho mọi IRQ. |
| 5. Bộ nhớ | Flash theo `.text + .rodata + .data` vì flash lưu dữ liệu khởi tạo. Đọc .text và .rodata theo các section mà linker tạo. Static RAM theo `.data + .bss`, gồm stack cấp phát tĩnh và ring. Mỗi run đo một ELF bằng `size -A` và ghi high-water theo task bằng max STACK_USED qua các lần quét, đơn vị byte. Stack high-water là mức sử dụng của vùng đã cấp phát. Các vùng flash khác như vector và stack handler MSP nằm ngoài công thức chỉ số này. |
| 6. Deadline miss | `100 × miss / n` (%). Deadline mỗi job là RELEASE + 20.000 µs. `n` gồm các release đã tới deadline khi đóng cửa sổ. Tính miss khi DONE muộn hơn deadline hoặc job thiếu DONE. Nếu cửa sổ chưa tới deadline của job thì loại job khỏi mẫu. |

Demo, load và stress dùng cùng cửa sổ 220 ms từ lịch release đầu tiên. Preempt đo trong cửa sổ LOW_BEGIN → LOW_END và IPC đo OWNER_IN → FIFO_OK. Jitter job pipeline và deadline pipeline chỉ áp dụng cho demo/load/stress. JSON ghi số mẫu theo từng run và min/median/max cho các tập có nhiều giá trị.

Timer và timestamp dùng guest time. Metadata ghi bước dương nhỏ nhất quan sát được khi đọc timer liên tiếp và tổng thời gian đo 64 lần ghi trace, kèm số phép thử để tính overhead trung bình. Bước quan sát phụ thuộc chi phí đọc và lượng tử timer. Overhead đi kèm phép đo, các chỉ số giữ nguyên giá trị quan sát. QEMU có thể thay đổi theo phiên bản và cách host lập lịch. Đây là kiểm chứng phần mềm và timing trên mô hình mô phỏng, chưa xác nhận timing hay WCET trên silicon.

## Chạy lại

Từ checkout sạch đã có platform, kernel và robot:

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s robot/tests -v
./robot/verify.sh
```

Harness chạy ba lần cho mỗi scenario bằng `make -C platform SCENARIO=<scenario> run size`. Nó lưu từng log UART/build, SHA đầy đủ, phiên bản công cụ và JSON của các run hợp lệ trong thư mục được in đầu lệnh. Có thể đặt `ROBOT_TIMEOUT` (giây, mặc định 90) và `CROSS` (mặc định `arm-none-eabi-`). Log fixture mang nhãn `SOURCE synthetic` và dùng `--synthetic`. Kết quả QEMU được đọc với `--sha <SHA đầy đủ>` khớp dòng nguồn của log.

## Kết quả QEMU

Chạy bằng QEMU 10.0.13 và arm-none-eabi-gcc 14.2.1 trên môi trường Linux tích hợp. Lệnh `./robot/verify.sh` thoát 0, **15/15 run PASS**. Mỗi scenario có ba run. SHA guest build [`f1e581bb2ab9b52649f5d9f452e9b1579275018e`](https://github.com/remjphong/lw_ros/commit/f1e581bb2ab9b52649f5d9f452e9b1579275018e), hợp từ robot `7a900c9`, platform `b8a7b8d` và kernel `6c55c0c`. Sáu test decoder dùng dữ liệu synthetic đạt PASS. Số liệu dưới đây lấy từ UART và ELF của các run QEMU.

| Scenario | Switch (µs) | READY → RUN (µs) | Thực thi job (µs) | Release jitter (µs) | CPU (%) |
|---|---|---|---|---|---|
| `demo` | 4 / 6 / 320 (n=426) | 11 / 28.5 / 666 (n=426) | 9 / 11 / 328 (n=30) | 60 / 102 / 654 (n=30) | 1.1 / 1.38 / 1.46 (n=3) |
| `preempt` | 6 / 27.5 / 70 (n=6) | 53 / 67 / 104 (n=6) | — | — | 100 / 100 / 100 (n=3) |
| `ipc` | 5 / 9 / 141 (n=24) | 10 / 84 / 313 (n=21) | — | — | 6.29 / 8.79 / 9.81 (n=3) |
| `load` | 4 / 6 / 115 (n=534) | 9 / 23 / 2306 (n=534) | 10 / 12 / 302 (n=30) | 55 / 73 / 137 (n=30) | 21.05 / 21.19 / 21.3 (n=3) |
| `stress` | 4 / 7 / 680 (n=324) | 10 / 5002 / 6695 (n=324) | 11 / 13 / 428 (n=30) | 54 / 75 / 244 (n=30) | 60.8 / 60.98 / 61.22 (n=3) |

Mỗi ô là min / median / max trên toàn bộ mẫu của ba run. Với jitter thực thi, lấy max trừ min trong cột thực thi job. Bước dương nhỏ nhất quan sát được là 1 µs trong cả 15 run. Overhead trung bình mỗi lần ghi trace theo từng run có phân bố 3.12 / 3.55 / 5.36 µs (n=15), mỗi run đo 64 lần. Khoảng cách giữa các cặp đọc phát hiện đổi tick là 5 / 7 / 38 µs (n=9).

| Scenario | Flash (byte/ELF) | Static RAM (byte/ELF) | High-water lớn nhất theo task ID (byte) | Sample / apply / drop | Miss / release đã tới deadline | Bản ghi ring qua ba run |
|---|---|---|---|---|---|---|
| `demo` | 4628 | 30000 | 0=64, 1=120, 2=104, 3=104 | 30/30/0 | 0/30 | 892 / 892 / 892 |
| `preempt` | 3265 | 29712 | 0=64, 1=88, 2=120 | — | — | 88 / 88 / 88 |
| `ipc` | 4179 | 29720 | 0=64, 1=88, 2=248 | — | — | 121 / 121 / 121 |
| `load` | 4700 | 30000 | 0=64, 1=96, 2=120, 3=104, 4=104 | 30/30/0 | 0/30 | 1038 / 1128 / 1038 |
| `stress` | 4704 | 30000 | 0=64, 1=96, 2=120, 3=104, 4=104 | 30/30/0 | 0/30 | 734 / 734 / 734 |

Tất cả scenario có ba ELF và không có bản ghi bị ghi đè. Ba scenario pipeline có tổng cộng 90/90 gói hợp lệ tại motor và 0/90 job trễ hạn trong cửa sổ đo. IPC quan sát được waiter chạy sau khi owner mở khóa, và FIFO vượt qua ca full, empty, copy, wrap.

Trích `preempt-1.log` ở dạng `us,event,task,value`. Task 1 là high và task 2 là low.

```csv
3244,LOW_BEGIN,2,0
7100,READY,1,0
7179,RUN,1,0
7213,HIGH_RAN,1,1
7230,RUN,2,0
23279,LOW_END,2,617289207
```

Các số liệu trên thuộc SHA tích hợp đã nêu. Chạy lại trên Ubuntu WSL sau khi ghép các SHA được QA duyệt để hoàn tất nghiệm thu trên máy của Phong.

Một lượt chạy trước đó trên cùng SHA đạt 14/15. Decoder loại `demo-1.log` vì timestamp guest lùi từ `11999,READY,3,0` đến `11051,SWITCH_BEGIN,-1,0`, chênh 948 µs. Firmware báo PASS về chức năng nhưng harness thoát 1. Bảng trên dùng lượt sau có 15 trace hợp lệ. Hiện tượng timestamp lùi cần được đối chiếu với phần timebase của platform trước khi chốt phép đo.
