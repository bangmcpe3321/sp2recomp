# Tình trạng — sp2recomp v1.0.6

Cập nhật 13/12/2026. **v1.0.6 là số phiên bản PC. Game cần dùng là USA v5.5.2.** Đây vẫn là port Windows x64 đang thử nghiệm.

Tải [bản Windows v1.0.6](https://github.com/bangmcpe3321/sp2recomp/releases/tag/v1.0.6). Xem [ghi chú phát hành](releases/v1.0.6.md), [kết quả kiểm tra gói](releases/v1.0.6-validation.json) và [hướng dẫn chơi](../v552/docs/PORTABLE-WINDOWS.md).

## Đã kiểm tra

- ZIP đạt kiểm tra CRC và đối chiếu SHA-256 cho cả 243 file. ZIP và checksum trên GitHub đã được xác minh trước khi phát hành.
- Helper đóng gói báo phiên bản 1.0.6. Cả start và prepare trong manifest đều dùng `sp2recomp-helper.exe`.
- Đạt 188 kiểm tra khởi động/chuẩn bị shader, 101 kiểm tra điều khiển và 28 kiểm tra ticket/import offline. Các fixture này không thay thế kiểm tra Easy Setup trực tiếp hoặc chơi game.
- Gói dùng renderer v1.0.6 đã được thử trong game trước đó. Các lần thử Far-out Station trên Ryzen 5 5600H và RTX 3060 Laptop GPU có texture, mực, ánh sáng và UI bình thường.
- Chưa chạy lại Easy Setup trực tiếp và gameplay từ ZIP phát hành cuối cùng. Runner import cũ thiếu file fixture. Bộ kiểm tra ticket/import hiện có đã đạt.
- Gói không chứa game, khóa, dữ liệu đã trích xuất, save hoặc cache của người chơi.

## Thay đổi trong v1.0.6

- Giảm chuẩn bị renderer lặp lại bằng tái sử dụng uniform upload, kiểm tra vùng buffer, texture binding và command snapshot có điều kiện bảo vệ.
- Giữ snapshot sau cập nhật CPU có nội dung giống hệt trong giới hạn kiểm tra. Vẫn xử lý thay đổi dữ liệu nguồn, GPU write và vòng đời upload.
- Copy SSE2 dùng ngưỡng 64 KiB. Tái sử dụng staging buffer và kết quả kiểm tra khả năng image. Giảm quét command không liên quan khi thoát màn và ưu tiên image allocation nhỏ trong giới hạn cache 128 MiB.
- Thêm kho shader có chỉ mục, nén lossless phần shader phía CPU, cache module variant và AES phần cứng có phương án dự phòng.
- Giữ tỉ lệ hình ảnh khi toàn màn hình, có FSR 1 tùy chọn và bảng thiết lập phiên chơi bằng Ctrl+F3.
- Tự giữ chuột khi game có focus và thả khi chuyển cửa sổ hoặc mở thiết lập. Điều này xử lý yêu cầu giữ nút chuột của bản cũ. Chưa xác nhận đã sửa lỗi ngắm dọc hoặc trôi camera được báo ở v1.0.5.
- Bỏ qua tutorial là tùy chọn, mặc định Tắt. Phải xác minh backup trước khi sửa save. Nếu backup thất bại, tắt bỏ qua tutorial cho lần chạy đó và thử khởi động bình thường.
- Bỏ cửa sổ launcher cũ làm phương án fallback. Chưa hoàn thành Easy Setup sẽ có hướng dẫn và log khởi động.
- Ghi và chuẩn bị pipeline đã biết là tính năng bật riêng, không bảo đảm bao phủ toàn bộ pipeline.

Thử nghiệm direct active-command index và gom log dọn command mới nhất không có trong release. GPU-generated draws, copy song song và các shortcut chưa chứng minh hiệu quả vẫn mặc định Tắt. Thay đổi số worker shader được hoãn. Chưa có DLSS, ray tracing, frame generation hoặc tách simulation để chạy 120 FPS.

## Giới hạn còn lại

- Chưa xác nhận 60 FPS ổn định hoặc không crash trong mọi màn. Các cảnh nặng vẫn có thể chậm. Số đo từ lộ trình chơi thủ công không phải cam kết FPS chung.
- Vẫn còn khựng khi chuyển màn. Có bảy shader bị từ chối do stage/header trong workload đã thử. Chưa xác minh toàn bộ shader và pipeline.
- Chưa có bản sửa tổng quát được xác nhận cho các báo cáo crash mesh-pool cũ và terrain bị đục ở màn Octo hé lộ đường đi.
- Chưa thử gameplay trên AMD Radeon hoặc máy RAM 8 GB. CPU AMD dùng cùng GPU NVIDIA không xác nhận tương thích Radeon.
- Linux, Proton, Steam Deck, macOS và online/multiplayer chưa được xác minh cho release này.

## Setup và dữ liệu

Dùng **Easy Setup** trong RecompLauncher **0.95.0-beta.1 trở lên**. NUP hoặc thư mục đã gộp cần có USA v5.5.2. XCI/NSP game gốc mã hóa cần update phù hợp và khóa từ máy của người chơi. Khóa được chọn theo từng game. DLC tùy chọn nằm trong Add-ons.

Dynamic resolution và ultrawide mặc định Tắt. Guard private memory mặc định là 10 GiB. Standard yêu cầu 5 GiB RAM trống trước khi chạy và giữ sàn runtime 2 GiB. Low memory yêu cầu 2 GiB trước khi chạy và sàn runtime tự động là 1 GiB. Các tùy chọn này không bảo đảm gameplay trên máy 8 GB.

Có thể chọn ngôn ngữ trước Play. Dữ liệu nằm dưới `recompdata`, gồm nội dung đã trích xuất, save, thiết lập, log và cache. Backup save trước khi nâng cấp. Không tự nhập save standalone hoặc thiết lập AppData.

Play thông thường kiểm tra bản ghi hoàn tất nhỏ và dấu cache. Thay đổi input không làm mất hiệu lực shader tương thích. Sau khi tự sửa asset hoặc nghi cache hỏng, đóng game và chạy **Verify Repair.cmd**. Shader không hợp lệ được giữ trong `recompdata/cache/shader-repair` rồi dựng lại các stage có thể tìm được, không khởi động gameplay. `Prepare Shaders.cmd` vẫn có để chủ động chuẩn bị shader.

Xem [tình trạng tiếng Anh đầy đủ](STATUS.md) và [lịch sử cũ](README-history_vi.md). [Kết quả v1.0.3](releases/v1.0.3-validation.json) chỉ là bằng chứng lịch sử của bản đó.
