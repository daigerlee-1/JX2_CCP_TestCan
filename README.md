# JX2 CCP TestCan

Vector CAN 장비로 JX2 CCP의 LED 전류와 밝기를 제어하는 Windows x64 시험 도구입니다. 포트별 전류는 UDS 요청으로 한 번 설정하고, 밝기는 CAN 메시지로 주기 전송합니다. 두 기능은 독립적으로 동작합니다.

| 기능 | 전송 방식 | 설정 범위 |
| --- | --- | --- |
| LED 전류 | 물리 UDS 요청 1회, RoutineControl `0xFACC` | 포트 2~9, 전류 원시값 0~255 |
| LED 밝기 | `L_HU_State` 200ms 주기 및 값 변경 시 전송 | 0~101단계 |
| 일반 진단 | 물리 또는 기능 주소로 UDS 요청 1회 | SID 포함 1~7바이트 |

**시험 전 확인** — 전류 설정은 확인창 없이 즉시 전송됩니다. 실제 ECU에서의 전류와 점등 동작은 검증 전입니다. 시험 벤치에서 대상 ECU와 채널, 통신 속도, 허용 전류를 확인하세요.

![Vector LED 포트 및 전류 제어](Docs/preview.png)

## 빠른 시작

Windows x64 배포 ZIP을 받은 경우 압축을 풀고 `JX2_CCP_TestCan.exe`를 실행합니다. Visual Studio는 필요하지 않습니다. CAN 통신에는 [Vector XL Driver Library](https://www.vector.com/en/business-unit/testing-validation-diagnostics/products/network-interfaces/xl-driver-library/)와 장비 드라이버가 필요합니다. 소스에서 실행하려면 [빌드](#빌드)를 참고하세요.

1. 실행 시 자동 검색된 Vector CAN 채널과 비트레이트를 확인한 뒤 **연결**을 누릅니다.
2. 오른쪽에서 LED 포트 2~9 중 하나를 선택하고 전류를 0~255의 십진수로 입력합니다. 기본 선택은 3번입니다. **전류 설정**을 누르면 확인창 없이 즉시 한 번 전송합니다. 응답 대기 중에는 중복 전송이 차단됩니다.
3. 밝기 단계는 0~101입니다. **밝기 송신 시작**과 **밝기 송신 정지**로 별도 제어합니다.
4. 왼쪽의 일반 UDS 입력창은 주소 방식을 선택해 사용합니다. 이 선택은 오른쪽 전류 제어에 영향을 주지 않습니다.
5. 시험을 마치면 **밝기 송신 정지**를 누르고 **연결 해제**를 선택합니다.

| 주소 방식 | 요청 ID | 응답 ID |
| --- | --- | --- |
| 물리 요청 | `0x784` | `0x78C` |
| 기능 요청 | `0x7DF` | `0x780` |

## LED 전류 설정

물리 요청 0x784와 응답 0x78C를 사용합니다. 연결이나 포트 선택, 전류 편집만으로는 요청이 나가지 않습니다. 전류값은 단위 변환 없이 전송합니다.

- UDS RoutineControl 요청은 `31 01 FA CC 0A PP II 00 00 00 00 00 00`입니다. PP는 포트, II는 전류입니다.
- 포트 3, 전류 80의 첫 프레임은 `10 0D 31 01 FA CC 0A 03`입니다.
- ECU의 Flow Control CTS를 받으면 `21 50 00 00 00 00 00 00`을 한 번 전송합니다. WAIT은 최대 3회, 허가 대기는 회당 1초입니다. 자동 재시도는 없습니다.
- 긍정 응답은 `71 01 FA CC`로 시작하는지 확인합니다. 실제 전류 및 ECU별 추가 상태값은 별도 확인합니다.

## LED 밝기 제어

표준 CAN ID `0x041`, DLC 8의 `L_HU_State`를 사용합니다. 선택한 LED 포트는 전류 설정에만 적용됩니다. 밝기 송신 전 동일 ID를 보내는 다른 노드가 없는지 확인하세요.

| 신호 | 설정 |
| --- | --- |
| HU_PwrState | 비트 0~1, 항상 2 |
| HU_HardReset_Available | 캡처 기준 비트 2를 1로 유지 |
| HU_L_AutoBrightState_New | Intel, 시작 비트 30, 길이 10, 설정 범위 0~101, 초기 선택 30 |
| 기타 비트 | 0 |

30단계는 `06 00 00 80 07 00 00 00`, 101단계는 `06 00 00 40 19 00 00 00`입니다. PE는 시작 시 1회, 이후 200ms 주기 및 값 변경 시 추가 송신으로 구현했습니다. Windows 스케줄링과 버스 상황에 따라 실측 간격은 달라질 수 있습니다. **송신 정지**, 연결 해제, 프로그램 종료 시 주기 송신이 중단됩니다. 정지는 밝기 0을 보내지 않습니다.

## DLL 검색 및 연결 문제 해결

채널을 검색하거나 연결하면 통신 기록에 실제로 불러온 `vxlapi64.dll` 경로와 파일 버전이 표시됩니다. 첫 번째 경로에서 로드, 필수 API 확인 또는 드라이버 초기화에 실패하면 두 번째 경로를 시도합니다.

| 우선순위 | 기본 설치 경로 | VN5640 채널 검색을 확인한 버전 |
| --- | --- | --- |
| 1 | `C:\Windows\System32\vxlapi64.dll` | 20.30.14.0 |
| 2 | `C:\Program Files (x86)\Vector Platform Manager\VtpDrivers\Common\vxlapi64.dll` | 11.0.14.0 |

| 증상 | 확인할 사항 |
| --- | --- |
| 두 경로 모두 실패 | Vector 장비 드라이버와 64비트 XL Driver Library를 설치하거나 복구한 뒤 **재검색**합니다. |
| 채널 없음 또는 오류 204 | 장비 연결 상태를 확인하고 **재검색** 후 실제 배선에 맞는 채널을 선택합니다. |
| 채널 초기화 권한 없음 | 다른 프로그램이 같은 채널의 초기화 권한을 사용 중인지 확인합니다. |
| TIMEOUT | 배선, 비트레이트와 응답 ID를 확인합니다. 쓰기 요청은 적용 여부를 확인한 뒤 다시 시도합니다. |

## 프로젝트 구조

루트의 `JX2_CCP_TestCan.sln`을 Visual Studio에서 엽니다. `JX2_CCP_TestCan.vcxproj`는 `Source/`의 프로그램을 빌드합니다. `Test/`의 두 실행 파일은 [테스트](#테스트)에서 별도로 빌드합니다.

| 경로 | 용도 | Git 관리 |
| --- | --- | --- |
| [Source/](Source/) | GUI와 리소스, Vector 드라이버 연동, UDS 및 LED 데이터 처리 | 포함 |
| [Test/](Test/) | 단위 테스트 `tests.cpp`, 화면과 통신 동작 검사 `Smoke.cpp` | 포함 |
| [Docs/](Docs/) | README에서 사용하는 화면 이미지 | 포함 |
| `bin/` | 프로그램 빌드 결과 | 제외 |
| `obj/` | 중간 산출물, 테스트 실행 파일과 화면 캡처 | 제외 |
| `Release/` | 외부 전달용 ZIP 보관 | 제외 |

`bin/`과 `obj/`는 빌드 중 생성됩니다. 새로 복제한 저장소에서는 첫 배포 시 루트에 `Release/`를 만듭니다.

## 빌드

Visual Studio 2022의 C++ 데스크톱 개발 도구, MSVC v143, Windows 10 이상 SDK가 필요합니다. 아래 명령은 프로젝트 루트에서 **x64 Native Tools Command Prompt for VS 2022**로 실행합니다.

### MFC (솔루션 기본 구성)

Visual Studio Installer의 개별 구성 요소에서 v143용 C++ MFC(x86 및 x64)를 설치합니다. 솔루션을 열어 Release x64로 빌드하거나 다음 명령을 사용합니다.

```bat
msbuild JX2_CCP_TestCan.sln /p:Configuration=Release /p:Platform=x64
```

실행 파일은 `bin\Release\Static\JX2_CCP_TestCan.exe`에 생성됩니다. MSB8041이 발생하면 MFC 구성 요소 설치 여부를 확인합니다.

### Win32 (배포용 구성)

```bat
msbuild JX2_CCP_TestCan.sln /p:Configuration=Release /p:Platform=x64 /p:UseOfMfc=false
```

실행 파일은 `bin\Release\false\JX2_CCP_TestCan.exe`에 생성됩니다.

### 배포

배포용 ZIP에는 위 실행 파일과 한글 사용 안내서만 포함하고 `Release/`에 보관합니다. Vector 드라이버는 대상 PC에 별도로 설치합니다. `obj\tests.exe`는 개발용 단위 테스트입니다.

## Vector 장비 사용

1. 프로그램 실행 후 통신 기록에서 DLL 경로와 검색된 채널 목록을 확인합니다.
2. 시험 벤치의 배선, 종단 저항, ECU 전원 및 CAN 사양을 확인합니다.
3. 드라이버에서 조회한 물리 CAN 채널 중 배선에 맞는 채널을 선택하고 비트레이트를 확인합니다. VN5640의 경우 이 PC에서는 Channel 13 [XL 12], Channel 14 [XL 13]이 확인됐습니다. 장비 구성에 따라 XL 인덱스가 다를 수 있습니다. 연결 시 채널 초기화 권한이 필요합니다. 장비를 교체하거나 오류 204(유효하지 않은 채널 마스크)가 발생하면 **재검색** 후 채널을 다시 선택하세요.
4. **연결** 후 주소 방식을 선택하고 SID부터 1~7바이트를 HEX로 입력합니다. 길이 바이트와 00 패딩은 자동 추가됩니다. 예를 들어 `3E 00` 입력 시 CAN 데이터는 `02 3E 00 00 00 00 00 00`입니다.
5. **1회 송신** 후 확인창에서 채널, 속도, ID, 데이터를 검토합니다. 기능 요청은 여러 ECU에 전달될 수 있으며 이 도구는 지정된 응답 ID 하나만 처리합니다.

**실장비 주의 사항** — 입력한 UDS 서비스의 허용 여부와 ECU별 데이터 형식은 검사하지 않습니다. 대상 ECU 사양에서 확인한 요청만 사용하세요. 실제 장비에서 검증하기 전에는 설치된 SDK의 `vxlapi.h`와 `VectorCan.h`의 XL API v3 선언 및 이벤트 레이아웃을 대조하세요.

## 지원 범위

- Classical CAN, 표준 11비트 ID, ISO-TP 일반 주소 지정을 사용합니다. 일반 UDS 입력과 응답은 단일 프레임만 지원하며 LED 전류 요청은 전용 분할 전송을 사용합니다. CAN FD는 지원하지 않습니다.
- 통신 기록의 TX LED와 TX REQ는 버스 전송 완료를 보장하지 않습니다.
- 응답 ID와 SID를 대조하며 일부 서비스는 서브 기능 또는 DID도 확인합니다. Positive SID는 실제 점등이나 저장 완료를 의미하지 않습니다.
- 최초 응답 대기는 1초입니다. NRC 0x78은 재송신 없이 5초씩 추가 대기하며 총 대기는 최대 15초입니다. 이 값은 시험용 가정입니다. 대기 중에는 다시 송신할 수 없습니다.
- 색상 등 추가 UDS 제어에는 ECU 진단 사양이 필요합니다.

## 테스트

Win32 Release 빌드 후 아래 명령으로 프로토콜 및 화면 동작을 검사합니다. 드라이버의 채널 목록만 조회하고 실제 CAN 포트는 활성화하지 않습니다.

```bat
cl /EHsc /std:c++17 /utf-8 /Foobj\tests.obj /Feobj\tests.exe Test\tests.cpp && obj\tests.exe
cl /EHsc /std:c++17 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /Foobj\Smoke.obj /Feobj\Smoke.exe Test\Smoke.cpp obj\Release\false\app.res user32.lib gdi32.lib /link /subsystem:console && obj\Smoke.exe
```

`Smoke.cpp`는 테스트용 응답으로 전류 전송 허가와 거부, 기능 요청을 검사하고 포트 선택과 입력 범위를 확인합니다. 화면은 `obj\preview.bmp`에 저장됩니다.

장비와 두 DLL이 설치된 환경에서는 아래 검사도 실행할 수 있습니다.

- `obj\Smoke.exe --scan`은 실제 CAN 채널 목록과 재검색 동작을 확인합니다.
- `obj\Smoke.exe --dll-search`는 두 DLL을 순서대로 검사합니다. 테스트 내부에서만 경로를 변경해 두 번째 경로로 전환되는지, 두 경로가 모두 없을 때 안내가 표시되는지 확인합니다.
