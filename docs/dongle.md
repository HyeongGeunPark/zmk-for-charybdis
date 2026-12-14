# Charybdis BLE 동글 구성

> 대상 브랜치: `my-keymap`<br>
> 현재 구성이 왜 이렇게 되어 있는지와, 구성을 바꿀 때 다시 밟기 쉬운 함정을
> 기록한다. 값의 출처는 각 설정 파일의 주석이며, 이 문서는 그 배경을 묶어 둔다.

## 1. 구성

```text
left half  --\
              BLE split (bond + 암호화) --> nice!nano v2 dongle --> USB 또는 BLE --> host
right half --/                                   central
```

| Target | ZMK 역할 | 하는 일 |
| --- | --- | --- |
| `charybdis_dongle` | central | keymap/layer/behavior 처리, host HID, ZMK Studio(USB), pointer 가공 |
| `charybdis_left` | peripheral | key position 송신 |
| `charybdis_right` | peripheral | key position과 PMW3610 raw motion 송신 |
| `settings_reset` | - | topology를 바꾸거나 처음 flash할 때 세 board 모두에 먼저 굽는다 |

- Central은 동글 하나뿐이다. `Kconfig.defconfig`가 동글에만
  `ZMK_SPLIT_ROLE_CENTRAL`을 켜고, peripheral 2개와 host profile 5개를 위해
  `BT_MAX_CONN`/`BT_MAX_PAIRED`를 7로 둔다.
- Split hop은 BLE connection interval인 약 7.5 ms이고, 동글의 USB poll
  interval은 1 ms다.
- 두 번째 keyboard set은 별도 설정이 필요 없다. BLE bonding이 set을 구분한다.

### 1.1 DTS 분리

- `charybdis_layout.dtsi`: 세 target 공통. 56-position matrix transform,
  physical layout, CPI behavior, scroll 배율 behavior. Physical layout에는 `kscan` property를 두지
  않고 각 target의 `chosen zmk,kscan`이 정하게 한다.
- `charybdis.dtsi`: 두 half의 hardware(kscan row, encoder, LED). 동글은 이
  파일을 include하지 않고 `zmk,kscan-mock`을 쓴다.
- Keymap은 세 target이 공유한다. 한쪽에만 있는 node(`&spi3`, encoder,
  `&sensors`, underglow chosen)를 keymap에서 참조하면 동글 build가 깨진다.
  Underglow와 encoder는 shield 파일에서 끈다.

### 1.2 트랙볼 경로

1. Right: `zmk,input-split`(reg 0)에 `device = <&trackball>`을 지정해 raw
   motion만 보낸다. Driver가 두 축이 함께 움직인 프레임을 event 하나로 묶어
   보고한다(`packed-xy`, §1.2.1).
2. Dongle: 같은 reg의 proxy를 두고, `trackball_xy`
   (`pixart,pmw3610-alt-xy-unpack`)가 proxy의 event를 받아 X와 Y로 풀어 다시
   낸다. `zmk,input-listener`는 proxy가 아니라 `trackball_xy`를 구독한다.
3. Scroll/snipe 같은 가공은 전부 동글 listener의 layer별 processor chain이다.

Listener가 동글에 있어야 하는 이유는 두 가지다. ZMK는 input listener를
central에만 build하고, layer state도 central의 것이다. Listener의 `layers`는
raw layer 번호이므로 keymap의 `SYMBOLS`/`SCROLL`/`SNIPE` define과 손으로
맞춘다.

#### 1.2.1 X와 Y를 event 하나로 묶는다 (2026-11-27 hardware 확인)

이유: driver는 한 프레임을 X event와 Y event로 따로 보고하고, split은 event마다
notification을 하나씩 보낸다. 두 축이 함께 움직이면 초당 최대 약 250개가
된다(센서 프레임 주기 약 8 ms에서 계산한 값). 7.5 ms 연결이 꾸준히 실어 나르는
양은 초당 약 266개로 추정한다(연결 event당 약 2개, Zephyr controller 코드를
읽고 낸 추정이며 측정하지 않았다). 추정이 맞다면 여유는 6%쯤뿐이다. 처리량이
조금만 떨어져도 right의 송신 queue(32칸)가 찬 채로 유지되어 포인터가 0.2~0.3초
(역시 계산값) 늦게 따라온다. 묶으면 프레임당 notification이 하나라 초당 최대
125개가 되고, 트랙볼이 쓰는 radio 시간이 절반이 된다. 포인터 갱신 주기는
그대로다.

결과(2026-11-27, 사용하며 관찰한 것이고 측정은 아니다): 동글에 BLE host를
연결해 쓸 때 원을 그리며 굴리면 늘 나타나던 밀림이 매우 드물어졌다. 완전히
없어지지는 않아서, 가끔 밀리는 듯한 움직임이 다시 보인다.

방식: 묶기와 풀기 모두 PMW3610 driver의 fork에 있다(§2). Driver는 한 프레임의
X와 Y를 동시에 아는 유일한 곳이라, 거기서 묶으면 X를 잡아 두고 Y를 기다리는
상태가 필요 없다. 처음에는 config 저장소의 input processor로 묶었으나 이 이유로
driver로 옮겼다.

- Right의 trackball node에 `packed-xy`: 두 축이 함께 움직인 프레임을
  `INPUT_REL_MISC` event 하나로 보고한다. 값 32 bit의 위 16 bit가 X, 아래 16
  bit가 Y다. 한 축만 움직인 프레임은 전과 같이 보고한다.
- Dongle의 `pixart,pmw3610-alt-xy-unpack`: `INPUT_REL_MISC`를 X(`sync` 꺼짐)와
  Y로 풀고, 나머지 event는 그대로 다시 낸다. Dongle build에서는 센서 driver가
  꺼져 있고 이 장치만 build된다.
- 묶는 형식은 driver 저장소의 `src/pmw3610_xy_pack.h` 한 곳에 있고 Zephyr에
  의존하지 않는다. `tests/test_xy_pack.c`로 PC에서 시험한다.

Flash 순서: **dongle 먼저, 그다음 right**. 새 dongle은 묶지 않은 event도 그대로
처리하므로 옛 right와 함께 동작한다. 반대로 새 right에 옛 dongle이면
`INPUT_REL_MISC`가 버려져 두 축이 함께 움직일 때 포인터가 움직이지 않는다.
Left는 바뀌지 않는다.

#### 1.2.2 2M PHY를 켠다 (2026-11-27 적용, hardware 확인 전)

이유: `packed-xy` 뒤에도 BLE host를 쓸 때 가끔 밀림이 남았다(§1.2.1). 남은
방법 가운데 radio 시간 자체를 줄이는 것은 PHY뿐이다. Notification 하나를
주고받는 시간은 1M에서 약 612 µs다: data 패킷 232 µs(29 byte), 응답 패킷
80 µs(10 byte), 패킷 사이 고정 간격 150 µs 두 번. 2M에서는 패킷이 120 µs와
44 µs가 되어 약 464 µs, 24%쯤 줄어든다. 모두 패킷 형식에서 계산한 값이고
측정하지 않았다. 고정 간격이 절반을 차지하므로 payload를 줄이는 것으로는 거의
줄지 않는다.

두 번째 이유는 동글의 시간표다. Controller는 연결마다 매 주기에 "최대 길이
패킷을 한 번 주고받을 시간"을 예약한다(`ull_central.c`의 `slot_us`). 동글은
left와 right의 예약 구간을 직접 배치하지만, BLE host와의 연결은 host가 시점을
정하므로 그 구간은 동글 시간표 위를 흘러 다니다가 half의 구간과 겹친다. 겹치면
둘 중 하나가 그 주기를 통째로 건너뛴다(`ticker.c`의 `ticker_resolve_collision`).
2M에서는 최대 길이 패킷(69 byte)이 664 µs에서 336 µs가 되어 예약 구간이
짧아지므로 겹침도 줄어든다. 구간 길이와 겹침이 줄어드는 정도는 추정이다.

방식: `charybdis.conf`의 `CONFIG_BT_CTLR_PHY_2M=n`을 `y`로 바꿨다. 꺼 둔 것은
제작자 설정(`ce0730c`)에서 온 것이다. Split은 `BT_AUTO_PHY_UPDATE`를 select하므로
연결될 때마다 host stack이 2M을 요청한다(Zephyr `conn.c`). BLE host와의 연결도
host가 2M을 지원하면 2M이 된다.

대가: 수신 감도가 약 3 dB 낮아진다. 송신 출력은 +8 dBm이다. 끊김이 늘면 이
설정부터 되돌린다.

Flash 순서: 세 보드 모두 올리되 순서는 상관없다. 한쪽만 2M을 지원하면 그
링크는 1M으로 남는다.

### 1.3 Studio와 battery

- Studio와 `studio-rpc-usb-uart` snippet은 동글에만 있다. Studio BLE
  transport는 끈다.
- 두 half의 battery 잔량은 동글이 가져와 host에 대신 보고한다
  (`ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING`/`_PROXY`).

### 1.4 Deep sleep은 끈다

두 half 모두 `CONFIG_ZMK_SLEEP`을 켜지 않는다. 2026-11에 5분 deep sleep을
넣었다가(`3185faf`) 하드웨어에서 써 본 뒤 되돌렸다.

이유: 한 half가 잠들어 연결이 끊기면 동글이 그 half를 다시 찾으려고 스캔을
시작한다. ZMK central은 연결되지 않은 peripheral이 하나라도 있으면
`BT_LE_SCAN_PASSIVE`(60 ms마다 30 ms)로 스캔하고, 모두 연결될 때까지 멈추지
않는다(`split/bluetooth/central.c`의 `start_scanning`). 동글의 라디오는
하나라서, 스캔이 깨어 있는 다른 half와의 7.5 ms 연결과 시간을 나눠 쓴다.
실제로 왼쪽이 잠든 동안 트랙볼 포인터가 매우 느리게 갱신되었고, 왼쪽 키를 눌러
다시 연결하자 곧바로 정상으로 돌아왔다. 두 half는 서로 다른 입력으로 깨어
있으므로, 한쪽만 깨어 있는 상황은 피할 수 없다.

잃는 것은 어림으로 쉬는 시간 1시간마다 half당 20~40 µA다. 하루 소모로는
왼쪽 약 3분의 1, 오른쪽 약 10~15%이며, 오른쪽은 트랙볼을 굴리는 시간이 소모를
좌우한다(ZMK power profiler 실측값과 PMW3610 데이터시트로 계산, 측정 아님).

다시 켤 때 알아둘 것:

- 키로 깨우려면 kscan에 `wakeup-source`가 있어야 한다.
- 동글에는 넣지 않는다. 깨울 키가 없고, `config/charybdis.conf`는 동글에도
  적용되므로 half별 conf에 둔다.
- PMW3610 드라이버는 트랙볼로 깨울 수 있게 일부러 PM action을 빼 두었다
  ([badjeff/zmk-pmw3610-driver#6](https://github.com/badjeff/zmk-pmw3610-driver/pull/6)).
  MOTION 핀이 level interrupt로 잠든 동안에도 켜져 남아 깨우는 신호가 된다.
  실제로 5분 뒤 트랙볼을 굴리면 잠시 뒤 동작했다.
- 하지만 ZMK는 잠들 때 ext-power(VCC)를 끄고, 이 센서는 그 VCC로 전원을 받는
  것으로 보인다(부팅 때 `product id 0xFF`가 나서 지연이 필요했던 것이 근거).
  그래서 위 동작이 실제 움직임 감지였는지, 잠들자마자 깨어나는 재부팅 반복이었는지는
  확인하지 못했다. 트랙볼로 확실히 깨우려면 `&{/EXT_POWER} { wakeup-source; };`로
  잠든 동안 VCC를 유지한다. 대신 VCC에 연결된 부품이 잠든 동안에도 전기를 쓴다.
- 깨어나는 것은 재부팅이라 runtime CPI가 400으로 돌아간다(§3).
- Right half에서는 트랙볼 움직임도 입력으로 친다. `ZMK_POINTING`이 켜져 있으면
  모든 input event가 idle timer를 초기화한다. Left half는 자기 키 입력만 센다.

## 2. 트랙볼 드라이버

[badjeff/zmk-pmw3610-driver](https://github.com/badjeff/zmk-pmw3610-driver)의
fork인
[HyeongGeunPark/zmk-pmw3610-driver-alt](https://github.com/HyeongGeunPark/zmk-pmw3610-driver-alt)의
`packed-xy` branch를 exact SHA로 pin한다. Fork는 upstream `main`의
`44b4a76`(2026-04-16) 위에 `packed-xy`와 풀기 장치(§1.2.1)만 얹은 것이다.
같은 계정의 `zmk-pmw3610-driver`는 inorichi driver의 fork로, 이력이 다른 별개의
코드이고 지금 build에는 쓰지 않는다.
Upstream을 따라갈 때는 그 위로 rebase한다. 2026-11-27 기준 upstream `main`은
`44b4a76` 그대로이고, `feat-frame-cap` branch(센서 화상 capture, 실험 단계)는
보고 경로를 건드리지 않는다.

- Compatible `pixart,pmw3610-alt`와 `CONFIG_PMW3610_ALT_*` namespace를 써서
  Zephyr 4.1 native `pixart,pmw3610` driver와 충돌하지 않는다.
- `cpi`, `swap-xy`, `invert-x`, `invert-y`가 devicetree 속성이다. 센서가
  회전 장착되어 있어 `swap-xy` + `invert-x` + `invert-y`를 쓴다. 이전
  software mapping `(x, y) = (-raw_y, -raw_x)`와 같다.
- Scroll, snipe, automouse는 driver 기능이 아니다. §1.2의 processor chain으로
  구성한다. 현재 scroll은 SYMBOLS와 SCROLL layer에서 수평만 반전하고
  `scroll_scaler`로 줄인다. 기본 배율은 1/2이고(smooth scrolling 기준,
  하드웨어에서 맞춘 값) 키로 바꿀 수 있다(§3.1). Snipe는
  `zip_xy_scaler 1 2`다.
- `CONFIG_PMW3610_ALT_INIT_POWER_UP_EXTRA_DELAY_MS`: nice!nano v2 + ext-power
  조합에서 cold boot 시 `Incorrect product id 0xFF`로 초기화가 실패한다.
  1000 → 300 → 100으로 줄였고 100은 cold boot에서 검증했다.
- `CONFIG_PMW3610_ALT_REST3_SAMPLE_TIME_MS=300`: 오래 멈춘 뒤 첫 움직임을
  놓치는 시간을 줄인다. Driver 기본값은 500 ms다.

### 2.1 Sampling rate

- 현재는 driver 기본값인 8 ms(125 Hz)다.
- PMW3610의 하드웨어 상한은 약 250 Hz다. Performance register에 1 ms mode는
  없다.
- 250 Hz로 올리려면 trackball node에 `force-awake`와 `force-awake-4ms-mode`를
  함께 넣는다. 다만 `force-awake`는 ZMK가 active인 동안 센서의 downshift를
  막아 right half의 battery 소모가 늘어난다. 동글을 통해 잔량을 볼 수 있으니
  소모를 관찰한 뒤 결정한다.

## 3. Runtime CPI

POINTER layer의 `&dpi (-1)` / `&dpi 1`은 input processor 배율이 아니라 센서의
실제 CPI를 바꾼다. Driver가 `sensor_driver_api.attr_set`으로
`PMW3610_ALT_ATTR_CPI`(enum의 첫 값, `attr = <0>`)를 노출하므로 driver는
수정하지 않았다.

Behavior module은 fork해서 쓴다:
[HyeongGeunPark/zmk-behavior-sensor-attr-cycle](https://github.com/HyeongGeunPark/zmk-behavior-sensor-attr-cycle).
Upstream 그대로는 이 구성에서 동작하지 않는다.

- Locality가 `EVENT_SOURCE`라 키를 누른 half에서 실행된다. CPI 키는 왼쪽,
  센서는 오른쪽이므로 `GLOBAL`로 바꿨다.
- `sensor_device`가 required phandle이라 센서가 없는 동글과 left가 link에
  실패한다. Optional로 바꾸고 NULL guard를 넣었다. 센서가 없는 target도
  index는 갱신해 서로 어긋나지 않는다.
- `param1`이 unsigned라 `-1`이 0xFFFFFFFF로 도착해 역방향이 동작하지 않았다.
  Signed로 계산한다.
- 값은 central(동글)이 정한다(2026-12-14 hardware 확인: CPI 키가 양방향으로
  동작한다. 어긋난 뒤 다시 맞는 것은 hardware에서 해 보지 않았다). 동글이
  keymap의 step을 "고를 index"로 바꾼 뒤 자신과 두 half에 보낸다. Step을 그대로
  보내던 때는 part마다 자기 index에 더했으므로, 혼자 재시작했거나 키 입력
  하나를 놓친 part는 계속 어긋난 채로 남았다. 이제는 다음 CPI 키 입력에서
  다시 맞는다. 세 board 모두 이 firmware여야 한다. 이전 firmware는 index를
  step으로 읽는다.
- `zmk_behavior_sensor_attr_cycle_value()`로 선택된 값을 읽을 수 있다. Scroll
  배율이 CPI를 상쇄하는 데 쓴다(§3.1).

단계는 400/600/800/1200이고 첫 값이 overlay의 `cpi`와 같아 현재 상태에서
cycle이 시작한다. 저장하지 않으므로 부팅할 때마다 400에서 시작한다. Snipe는
선택된 CPI에 비례해 따라간다. Scroll은 따라가지 않도록 상쇄한다(§3.1).

### 3.1 Runtime scroll 배율 (2026-12-14 hardware 확인)

`&scrl (-1)` / `&scrl 1`은 scroll 배율을 한 단계 느리게/빠르게 한다. POINTER
layer에서는 CPI 키 바로 위(`E R`), RMOUSE layer에서는 CPI 키 옆(`9 0`)이다.

ZMK의 `zip_scroll_scaler`는 배율을 listener entry의 parameter로 받으므로 build
때 정해진다. 그래서 이 저장소의 `zmk-scale-step/`에 둘을 직접 만들었다.

- `zmk,input-processor-scale-step`: 배율 목록(`scales`) 가운데 하나로
  scaling하는 processor. Node는 `charybdis_dongle.overlay`의 `scroll_scaler`다.
- `zmk,behavior-scale-step`: 그 processor의 단계를 옮기는 behavior(`&scrl`).

정해 둔 것:

- 단계는 1/4, 1/3, 1/2, 3/4, 1/1, 3/2, 2/1이고 1/2에서 시작한다. 양 끝에서
  멈추며 돌지 않는다. CPI cycle과 다른 점이다. 끝에서 반대쪽 끝으로 넘어가면
  속도가 갑자기 뒤집히고, 멈추면 한쪽으로 끝까지 눌러 알려진 상태로 돌아갈 수
  있다.
- 저장하지 않는다. CPI와 같이 부팅할 때마다 1/2에서 시작한다.
- CPI를 상쇄한다. 센서는 CPI에 비례해 count를 내므로, 상쇄하지 않으면 CPI를
  올릴 때 scroll도 같은 비율로 빨라진다(2026-12-14 hardware 확인). Processor가
  배율에 `cpi-reference / 현재 CPI`를 더 곱해 이를 되돌린다. 기준은 400이다.
  1/2을 맞춘 CPI이자 센서가 부팅할 때의 값이다. `scroll_scaler`에서
  `cpi-behavior`와 `cpi-reference`를 빼면 상쇄하지 않는다.
- 동글은 센서의 CPI를 읽지 못한다. 자신이 right에 마지막으로 고르게 한 값을
  쓴다. 그래서 CPI가 400이 아닐 때 동글과 right 가운데 하나만 재시작하면 둘이
  어긋난다. 재시작한 쪽만 400으로 돌아가기 때문이다. 그동안 scroll 속도는 두
  CPI의 비율만큼 틀리고, 다음 CPI 키 입력에서 둘 다 다시 맞는다. Right가
  연결된 것을 동글이 알고 CPI를 다시 보내면 없앨 수 있으나, 이 ZMK revision의
  central에는 그 event가 없어 넣지 않았다.
- Behavior의 locality는 기본값인 central이다. Listener와 processor가 동글에
  있어 half로 보낼 것이 없다. 따라서 §4.2의 이름 길이 제한에 걸리지 않지만
  node 이름은 8자(`scrl_stp`)로 두었다.
- Keymap이 세 target 공통이라 `scrl_stp` node는 `charybdis_layout.dtsi`에 두고
  `processor` phandle만 동글 overlay에서 붙인다. `&dpi`와 같은 방식이다. Half는
  이 node에 대해 아무 코드도 build하지 않는다(Kconfig가 central로 제한한다).
- 나눗셈에서 버려지는 값은 listener의 remainder에 누적한다
  (`track-remainders`). 이 처리가 없으면 느린 scroll이 0으로 깎여 움직이지
  않는다.
- Device의 init priority는 `CONFIG_INPUT_INIT_PRIORITY`다. Init 함수는 없지만,
  Zephyr는 devicetree에서 가리키는 device보다 먼저 초기화되는 device가 있으면
  build를 실패시킨다. Processor가 CPI behavior를 가리키고 그 behavior가 이
  priority에 있다.

확인한 것(2026-12-14):

- Hardware: 두 layer의 키로 scroll 속도가 단계별로 바뀌고, CPI를 바꿔도 scroll
  속도가 그대로다. 세 board에 모두 올린 상태에서 사용하며 본 것이고 측정은
  아니다.
- PC: Processor와 CPI behavior의 소스를 가짜 header로 host에서 compile해, 같은
  움직임이 네 CPI에서 같은 scroll 출력을 내는 것과, 한쪽만 재시작한 뒤 다음
  CPI 키 입력에서 다시 맞는 것을 확인했다. 뒤의 것은 hardware에서 해 보지
  않았다.

정하지 않은 것: 배율의 범위와 기준 CPI. 이전 firmware에서 800 CPI로 쓰던 scroll
속도는 지금의 1/1 단계다(이전에는 count에 1/2만 곱했고 800 CPI의 count는 400의
두 배다). 따라서 부팅 직후의 1/2은 그 절반이고, 범위는 그 속도의 1/4배에서
2배다. 기준을 800으로 옮기면 1/2이 이전 속도와 같아진다. 써 보고 정하기로
했다.

별도 저장소로 빼지 않은 이유: `zephyr/module.yml`이 있으면 ZMK의 build
workflow가 config 저장소 자체를 module로 올린다(`ZMK_EXTRA_MODULES`). 저장소
하나로 끝나고 `west.yml`에 pin을 하나 더 두지 않아도 된다.

## 4. 함정

### 4.1 DTS는 Kconfig보다 먼저 처리된다

Zephyr는 devicetree를 Kconfig보다 먼저 preprocess한다. 그래서 keymap이나
overlay의 `#if defined(CONFIG_SHIELD_CHARYBDIS_RIGHT)` 같은 guard는 항상
거짓이고, 그 블록은 build error 없이 사라진다. Shield별 DTS는 그 shield의
overlay에 직접 둔다. 예전 keymap의 `&trackball` override가 실제로 한 번도
적용되지 않았던 원인이 이것이다.

### 4.2 Split behavior node 이름은 8자 이하

Central이 peripheral로 behavior를 보낼 때 이름을 고정 길이 field에 담는다
(`ZMK_SPLIT_RUN_BEHAVIOR_DEV_LEN` = 9, 8자 + null). 더 길면 잘린 채 도착하고
peripheral은 `-EINVAL`로 실패한다. Build 경고가 없고 증상은 "키를 눌러도
아무 일이 없다"뿐이다. Peripheral의 USB log에서만 보인다.

```
split_svc_run_behavior: dpi_cycl with params 1 0: pressed? 1
<err> zmk: Failed to invoke behavior dpi_cycl: -22
```

처음 이름 `dpi_cycle`(9자)이 이 경우였고 `dpi_cyc`로 줄여 해결했다.

### 4.3 동글 LED가 깜빡인다

동글 LED가 약 0.5초 주기로 pulse하며 펌웨어로 끌 수 없다. 같은 board인 두
half는 깜빡이지 않고, P0.15를 gpio-hog로 low에 고정해도 멈추지 않았다.
Battery 없이 USB 전원만 받으면 charging IC가 충전 시도와 완료 판단을 반복하는
것으로 본다. 불투명 tape를 붙이거나 시야 밖에 둔다.

### 4.4 USB가 인식되지 않고 bootloader도 안 잡힌다

증상: USB 장치로 잡히지 않고, bootloader 진입 시 적색 LED가 평소보다 약 2배
빠르게 깜빡인다. 빠른 깜빡임은 bootloader가 USB 호스트와 열거되지 않았다는
뜻이라 펌웨어 문제가 아니라 USB 데이터 라인 접촉 문제로 본다.

해결: 다른 USB 포트에 꽂으니 인식됐다. 같은 포트에서 계속 안 잡히면 케이블을
바꾸고, 그래도 안 되면 USB-C 커넥터 납땜을 확인한다.

### 4.5 Half 하나가 끊긴 뒤 리셋 전까지 돌아오지 않는다 (설정 적용, 관찰 중)

증상: 2026-11-19에 right, 2026-11-20에 left가 동글에서 끊긴 뒤 다시 붙지
않았다. 끊긴 half의 reset 버튼을 누르면 곧바로 연결된다. 펌웨어는 2026-11-09에
구운 `4dd95d7` 빌드이고 그 뒤 열흘은 문제가 없었다.

배제한 것:

- 배터리 방전: reset으로 살아난다.
- 동글: 11-20에는 동글이 USB에서 다시 잡힌 기록이 없고, half만 reset해서
  풀렸다. 다시 부팅한 half와 끊긴 뒤 재시작한 half는 동글에 똑같은
  advertising(high-duty directed 뒤 low-duty directed)을 보이므로, 동글 쪽이
  막힌 상태라면 half reset으로 풀리지 않는다.
- Deep sleep: §1.4대로 꺼져 있고, sleep 빌드라면 키 입력으로 깨어난다.
- `9ebbeff` → `4dd95d7` 변경: input split queue 수정(zmkfirmware/zmk#3110)은
  `zmk,input-split` node가 없는 left에는 build되지 않는다. Zephyr revision도
  같다. `4dd95d7` 이후 upstream 14개 커밋(`4de31336`까지)에는 split BLE, 전원,
  Zephyr 관련 변경이 없다.

코드에서 확인한 것(`4dd95d7`):

- Peripheral은 `recycled()` 콜백에서만 advertising을 다시 시작한다
  (`app/src/split/bluetooth/peripheral.c`). `advertising_cb()`는 실패하면 log만
  남기고 재시도하지 않는다.
- 이 Zephyr는 fatal error에서 재부팅하지 않고 CPU를 멈춘다
  (`kernel/fatal.c`의 weak `k_sys_fatal_error_handler`). ZMK는 이를 바꾸지
  않고 watchdog도 없다.

추정 원인(확정 아님, 당시 log 없음): half가 fatal error로 멈췄다. 후보는 BLE
controller의 `BT_CTLR_ASSERT_OVERHEAD_START` 검사(기본 켜짐)로, 같은 board에서
"hardware reset만 통한다"는 보고가 zmkfirmware/zmk#3331에 있다. 차선 후보는
CPU는 살아 있으나 advertising이 다시 시작되지 않는 경우다.

다시 생기면, **reset을 누르기 전에** 끊긴 half를 USB로 PC에 꽂는다.

- 정상 half는 USB 장치 `VID_1D50&PID_615E`로 잡힌다(2026-11-19에 세 board가
  모두 이렇게 잡혔다). 잡히면 CPU는 살아 있고 BLE만 멈춘 것이다.
- 잡히지 않으면 CPU 정지다.
- 확인은 이벤트 로그 `Microsoft-Windows-Kernel-PnP/Configuration`에서
  `VID_1D50`을 찾는다. 동글의 일련번호는 `71FB7A39AFC7297C`이고 두 half는
  `75D390A2EAA253DA`, `D5597B23C2911C17`이다(어느 쪽이 left인지는 미확인).

조치(2026-11-22): 끊긴 half를 reset 전에 USB에 꽂아도 반응이 없어 CPU 정지로
보았다. zmkfirmware/zmk#3331을 참고해 아래 설정을 `config/charybdis.conf`에
넣었다(세 target 공통). 늦은 radio event를 assert 대신 건너뛴다. 빌드
(`c6e5f15`)의 Kconfig 출력에서 세 target 모두 적용된 것을 확인하고 펌웨어를
board에 올렸다.

```
CONFIG_BT_CTLR_ADVANCED_FEATURES=y
CONFIG_BT_CTLR_ASSERT_OVERHEAD_START=n
```

다른 fatal error까지 덮으려면 `k_sys_fatal_error_handler()`를 재정의해
`sys_reboot()`하는 작은 module이 필요하다. `CONFIG_RESET_ON_FATAL_ERROR`는 이
fork에 없다.

동글 쪽에는 이번 증상과 무관한 미해결 버그가 둘 있다. `start_scanning()`이
scan 시작에 실패하면 다시 scan하지 않는 것(zmkfirmware/zmk#3538)과, BLE host가
끊길 때 battery level 배열 밖에 쓰는 것(zmkfirmware/zmk#3522, 동글을 BLE
host에 붙여 쓸 때만 해당)이다.

## 5. Build와 flash

- Build는 GitHub Actions에서만 한다. 이 PC에는 west/Zephyr SDK workspace가
  없다.
- `config/west.yml`의 ZMK revision과 `.github/workflows/build.yml`의 reusable
  workflow ref는 같은 SHA여야 한다. 하나만 올리지 않는다.
- `README.md`와 `docs/**`만 바뀐 push는 build를 돌리지 않는다. 수동 build는
  `workflow_dispatch`로 한다.
- 저장소 root의 `zephyr/module.yml` 때문에 workflow는 `config/`를 임시
  directory로 복사해 west workspace를 만들고, 저장소는 module로만 올린다
  (§3.1). 저장소 root에 west workspace를 직접 만들면 Zephyr의 `zephyr/`
  directory와 겹치므로 그렇게 하지 않는다.
- 처음 flash하거나 topology를 바꿀 때는 세 board 모두에 `settings_reset`을
  먼저 굽고 left, right, 동글 순으로 production image를 굽는다. 기존 bond가
  남아 있으면 동글이 두 half를 잡지 못하고, host 재페어링이 한 번 생긴다.
- 동글에는 키가 없으므로 UF2 bootloader는 물리 double-reset으로만 들어간다.
