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

## Kết quả QEMU trên bản tích hợp 9263808

Firmware và decoder của commit tích hợp `9263808fccd2256331deb4a4b4e5bf344e470161` được kiểm tra bằng QEMU 10.2.1, arm-none-eabi-gcc 14.2.1, GNU Make 4.4.1 và Python 3.14.4. Gói bằng chứng `RobotOS-QEMU-9263808.tar.gz` gồm transcript dọn build, 15 log UART/build, 15 JSON và `tools.txt`. Transcript ghi **15/15 PASS**. Đối chiếu lại từng log bằng decoder cho kết quả khớp 15 JSON. SHA-256 của gói là `4290a0b2b8093df44901a978ff0e48b39f5b11933c8ac12e84c04c0c4981acb5`. Các bảng gộp mẫu thô của ba lượt cho mỗi scenario.

| Scenario | Switch (µs) | READY → RUN (µs) | Thực thi job (µs) | Release jitter (µs) | CPU (%) |
|---|---|---|---|---|---|
| `demo` | 3 / 4 / 43 (n=426) | 9 / 18 / 516 (n=426) | 7 / 8.5 / 234 (n=30) | 62 / 96.5 / 292 (n=30) | 0.76 / 0.89 / 0.97 (n=3) |
| `preempt` | 4 / 19.5 / 41 (n=6) | 37 / 47.5 / 64 (n=6) | — | — | 100 / 100 / 100 (n=3) |
| `ipc` | 3 / 6.5 / 48 (n=24) | 9 / 48 / 216 (n=21) | — | — | 4.57 / 4.81 / 5.01 (n=3) |
| `load` | 3 / 5 / 323 (n=579) | 7 / 16 / 2202 (n=579) | 7 / 9 / 399 (n=30) | 56 / 173.5 / 418 (n=30) | 20.71 / 20.86 / 21.42 (n=3) |
| `stress` | 2 / 5 / 71 (n=324) | 7 / 4960 / 6423 (n=324) | 9 / 11 / 191 (n=30) | 64 / 177 / 321 (n=30) | 60.58 / 60.8 / 60.91 (n=3) |

Mỗi ô là min / median / max trên toàn bộ mẫu của ba run. Độ rộng jitter thực thi (max − min) là 227 µs cho demo, 392 µs cho load và 182 µs cho stress. Bước dương nhỏ nhất quan sát được là 1 µs trong cả 15 run. Overhead trung bình mỗi lần ghi trace theo từng run có phân bố 1.48 / 2.06 / 6.92 µs (n=15), mỗi run đo 64 lần. Khoảng cách giữa các cặp đọc phát hiện đổi tick là 7 / 11 / 20 µs (n=9).

| Scenario | Flash (byte/ELF) | Static RAM (byte/ELF) | High-water lớn nhất theo task ID (byte) | Sample / apply / drop | Miss / release đã tới deadline | Bản ghi ring qua ba run |
|---|---|---|---|---|---|---|
| `demo` | 4628 | 30000 | 0=64, 1=120, 2=104, 3=104 | 30/30/0 | 0/30 | 892 / 892 / 892 |
| `preempt` | 3265 | 29712 | 0=64, 1=88, 2=120 | — | — | 88 / 88 / 88 |
| `ipc` | 4179 | 29720 | 0=64, 1=88, 2=248 | — | — | 121 / 121 / 121 |
| `load` | 4700 | 30000 | 0=64, 1=96, 2=120, 3=104, 4=104 | 30/30/0 | 0/30 | 1128 / 1250 / 1128 |
| `stress` | 4704 | 30000 | 0=64, 1=96, 2=120, 3=104, 4=104 | 30/30/0 | 0/30 | 734 / 734 / 734 |

Mỗi scenario có ba lần đọc kích thước ELF và không có bản ghi bị ghi đè. Ba scenario pipeline có tổng cộng 90/90 gói hợp lệ tại motor và 0/90 job trễ hạn trong cửa sổ đo. IPC quan sát được waiter chạy sau khi owner mở khóa, và FIFO vượt qua ca full, empty, copy, wrap.

Trích `preempt-1.log` ở dạng `us,event,task,value`. Task 1 là high và task 2 là low.

```csv
2269,LOW_BEGIN,2,0
7190,READY,1,0
7247,RUN,1,0
7270,HIGH_RAN,1,1
7283,RUN,2,0
22299,LOW_END,2,995165537
```

Tỷ lệ miss quan sát được là 0% trong 90 job đã đến deadline. Chi phí trace, việc chen IRQ và lịch chạy trình giả lập ảnh hưởng kết quả. Các giá trị lớn nhất quan sát được chưa xác lập WCET trên Cortex-M3 thật.

Ở bản thử trước `f1e581b`, một log từng bị loại do timestamp lùi 948 µs. Cả 15 trace của đợt nghiệm thu `9263808` đều vượt qua kiểm tra thứ tự timestamp.
