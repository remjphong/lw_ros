# Dàn ý bảo vệ RobotOS

1. **Bài toán và phạm vi (1 phút).** Trình bày kernel tối giản trên Cortex-M3, cấp phát tĩnh, chu kỳ sensor 20 ms và tiêu chí đúng thứ tự, đúng dữ liệu, đúng hạn.
2. **Kiến trúc (2 phút).** Vẽ sensor → FIFO → controller → FIFO → motor. Giải thích sequence, bảng oracle, bản sao trong FIFO, snapshot dùng mutex và vì sao thứ tự ưu tiên là 3 → 2 → 1.
3. **Ngữ cảnh và bộ lập lịch (2 phút).** Mô tả SysTick đánh thức high, PendSV giữ PSP riêng và lưu r4–r11. Chỉ hai marker của phần switch được đo. Giải thích canary và high-water.
4. **Demo preempt và IPC (2 phút).** Trên log guest, chỉ LOW_BEGIN, READY/RUN của high, HIGH_RAN, lần low chạy lại và LOW_END. Chỉ waiter xin khóa trong lúc owner giữ khóa, rồi chỉ thứ tự mở khóa và handoff. Nhắc FIFO wrap và bản sao dữ liệu.
5. **Kết quả pipeline (2 phút).** Chiếu cùng một cửa sổ cho demo/load/stress. Nêu SHA, số lần chạy, số mẫu, drop, deadline, overhead và các phân bố switch/dispatch/jitter. Đối chiếu footprint ELF với stack high-water.
6. **Giới hạn và hỏi đáp (1 phút).** Phân biệt timing guest với timing phần cứng. Giải thích cách harness loại log timeout, FAIL hoặc overflow. Chuẩn bị trả lời khi nào deadline chưa tới cuối cửa sổ, vì sao RUN đứng trước lệnh đầu tiên của task và vì sao high-water đã nằm trong RAM tĩnh.
