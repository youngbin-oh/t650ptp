# T650Ptp

Logitech T650 (Unifying 수신기)를 Windows 11 **Precision Touchpad**로
사용하기 위한 UMDF2 HID 미니포트 드라이버.

## v1.0.6 (드라이버 1.0.0.31)

정상 동작을 확인한 1.0.0.30에서 사용되지 않는 함수 1개와 상태/통계 변수
3개를 제거한 정리판이다. 접촉 처리, 높은 호스트 우선순위와 입력 지연
진단 로그는 유지한다. .30의 실제 사용자 시험 결과와 .31의 빌드/재생
검증은 구분한다. [정리 범위와 검증](docs/cleanup-1.0.0.31.md).

## v1.0.5 (드라이버 1.0.0.30)

CPU 부하가 높은 PC에서 커서가 끊기고 스와이프가 탭으로 오인되던 증상을
해결한 시험 완료 패키지다. `UmdfHostPriority=PriorityHigh`를 적용해
입력 드라이버 호스트의 스케줄링 우선순위를 높였다. 부팅 시 실행 순서를
변경하는 설정은 아니다.

이전 진단판 1.0.0.29와 비교한 동작 변경은 이 설정뿐이다. 실제 사용자 시험에서
Win+Tab 중 커서 끊김과 세 손가락 스와이프 오작동이 사라졌다.
현재판에는 그 전에 수정한 접촉 ID/해제 처리, 프레임 조립, 입력 큐와
비동기 I/O 처리도 포함된다. 옛 배포판에 우선순위만 적용한 조합은 시험하지 않았다.

[변경 내용과 검증 범위](docs/local-1.0.0.30.md),
[남아 있는 코드와 정리 가능 항목](docs/code-scope-1.0.0.30.md).

## 구성

```
Logitech T650 ──RF──> Unifying 수신기 ──USB──> T650Ptp.dll (UMDF HID miniport)
                                                      │  hidclass → PTP HID
                                              Windows 11 터치패드 스택
```

- `driver/`  — 드라이버 소스 (device.c, hidpp.c, descriptor.h, util.c, log.c)
- `probe/`   — 프로토콜 프로브/검증 도구 (hidpp.py, capture.py, desc_check.py, feeder.py, verify.py)
- `service/` — `ptp_bridge.py`: 폴백 브릿지 (드라이버가 수신기 접근 불가 시)
- `build.ps1` — EWDK로 빌드+테스트서명 → `dist/` + 배포용 `T650Ptp.zip`
- `install.ps1` / `install.cmd` — 인증서 신뢰 + 패키지 설치 + 장치 생성 +
  T650이 붙은 수신기의 레거시 입력 인터페이스만 자동 비활성화
- `uninstall.ps1` / `uninstall.cmd` — 제거 + 레거시 인터페이스 복원

## 배포판 설치 (빌드 없이 사용)

GitHub Release의 `T650Ptp.zip`을 받아 압축 해제 후:

1. **`install.cmd` 더블클릭** → UAC 승인 → 끝
   (인증서 신뢰 → 드라이버 패키지 등록 → 가상 장치 생성 →
   T650이 붙어있는 수신기의 cooked 마우스 인터페이스만 자동 비활성화)
2. 제거는 **`uninstall.cmd` 더블클릭**.

- EWDK/파이썬/개발도구 불필요. x64 Windows 11 (빌드 22000 이상), 관리자 승인 필요.
- 테스트 서명 인증서가 로컬 머신의 Root+TrustedPublisher에 등록된다.
- 수신기가 여러 개 꽂혀 있어도 드라이버가 T650이 실제로 페어링된
  수신기를 찾고, 설치기는 그 수신기의 인터페이스만 건드린다.
- 설치 시 T650이 절전이고 수신기가 여러 개면 어느 수신기인지 못 정해
  인터페이스 비활성화를 건너뛴다 — 패드를 깨운 뒤 install.ps1을
  한 번 더 실행하면 된다(재실행 안전).

## 사전 조건

- **T650을 Unifying 수신기에 페어링**해 둘 것 (Logitech Unifying Software로).
  드라이버는 수신기 안의 페어링된 디바이스에 HID++로 접근한다.
- **빌드 환경**: EWDK ISO를 `tools\ewdk.iso`에 두면 `build.ps1`이 자동
  마운트한다 (또는 `.\build.ps1 -EwdkIso D:\path\to.iso`).
  설치된 WDK+VS가 있으면 `build.cmd`로 바로 빌드해도 된다.
- 패키지는 자체 테스트 서명으로 배포되며 Microsoft 인증 드라이버는 아니다.
  설치기는 공개 인증서를 Root+TrustedPublisher에 등록한다.

## 빌드 & 설치

```powershell
# 관리자 PowerShell
.\build.ps1            # 빌드 → DLL 서명 → 카탈로그 생성/서명 → dist\
.\install.ps1          # cert 신뢰 + pnputil + 장치노드 생성
```

`build.ps1`이 `T650PtpTest` 자체서명 코드서명 인증서가 없으면 자동 생성해
`dist\T650PtpTest.cer`로 내보내고, `install.ps1`이 이를 신뢰 저장소에 넣는다.

설치한 버전과 다른 바이너리를 빌드할 때는 `driver/T650Ptp.vcxproj`의
`TimeStamp` (DriverVer)를 먼저 올려야 Windows가 기존 패키지와 구분한다.
EWDK는 빌드에만 필요하다. 배포 ZIP을 보관했다면 EWDK ISO를 탑재 해제하고
삭제해도 현재 드라이버 사용이나 ZIP으로 재설치하는 데 영향이 없다.

## 설치 후 주의 — 레거시 입력 경로

T650의 cooked HID 인터페이스(수신기의 MI_01)가 켜져 있으면 Windows에
입력이 **이중으로** 들어가 탭/드래그가 망가진다. `install.ps1`이
T650이 실제로 붙은 수신기의 MI_01만 자동으로 끄므로(`-KeepCooked`로
생략 가능) 수동 조치는 필요 없다. `uninstall.ps1`은 제거 시 다시 켠다.

## 검증

```powershell
python probe\verify.py        # 컬렉션 열거 (0x0D/0x05 PTP, 0x0D/0x0E cfg, 0xFF42 vendor)
python probe\feeder.py circle # 드라이버 통해 커서 원운동 주입 — T650 없이 경로 검증
python probe\feeder.py status # 드라이버 상태 feature 리포트
python probe\capture.py 10    # 실제 T650 raw 이벤트 덤프 (패드 터치하면서)
```

로그: `C:\ProgramData\T650Ptp\driver.log` (wudfhost 내부에서 기록).

## 현재 한계

- 자체 테스트 서명 패키지이며 WHQL/attestation 인증을 받지 않았다.
- PTP 인증 블롭(RID_PTPHQA)은 커뮤니티 레퍼런스 값이며 실제 장치 인증이 아니다.
- 수신기를 다른 앱(SetPoint/Logi Options)과 공유 시 동시 동작 미검증.
- 1.0.0.30의 장기 사용, 재부팅 및 절전 복귀 회귀시험은 별도로 완료했다고 주장하지 않는다.
