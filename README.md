# xv6 Kernel Projects

교육용 운영체제 [xv6-riscv](https://github.com/mit-pdos/xv6-riscv)의 커널을 직접 고치면서 system call, 스케줄러, 가상 메모리, 페이지 교체를 구현한 프로젝트입니다. 프로젝트 1~4는 서울과학기술대학교 Operating System Design 수업(2026년 1학기)에서 진행했고, 프로젝트 5에서는 남아 있던 문제를 고쳤습니다.

| 프로젝트 | 구현한 것 | 바뀐 코드 |
| --- | --- | --- |
| [1. System calls](1-system-calls) | `getnice`, `setnice`, `ps`, `meminfo`, `waitpid` | [커밋 보기](../../commit/ef22027) |
| [2. EEVDF scheduler](2-eevdf-scheduler) | Round Robin을 리눅스의 EEVDF 방식으로 교체 | [커밋 보기](../../commit/beb9ace) |
| [3. Virtual memory](3-virtual-memory) | `mmap`, `munmap`, `freemem`, page fault 처리 | [커밋 보기](../../commit/2fa743e) |
| [4. Page replacement](4-page-replacement) | swap in/out, clock 알고리즘 | [커밋 보기](../../commit/60a4071) |
| [5. Improvements](5-improvements) | 프로젝트 1~4에서 찾은 문제를 재현하고 수정 | [커밋 보기](../../commits/main/5-improvements) |

각 폴더는 이전 프로젝트를 이어받은 완성본이라 따로 빌드할 수 있습니다. **바뀐 코드**를 누르면 그 프로젝트에서 추가하고 고친 부분만 볼 수 있습니다.

## 프로젝트 5에서 개선한 점

프로젝트 1~4를 다시 살펴보면서 찾은 문제를 고쳤습니다. 문제를 재현하는 테스트를 만들고 고치기 전과 후를 비교했습니다. 1~4번 폴더에는 고치기 전의 코드가 그대로 있습니다.

| 문제 | 고치기 전 | 고친 후 |
| --- | --- | --- |
| nice 0~19에서 vruntime이 늘지 않음 | nice 15는 nice 10과 함께 실행하면 CPU를 받지 못함 | 3.04배로 나눔 (이론값 3.06배) |
| 오래 자다 깨어난 프로세스가 CPU를 독차지 | 약 10배 | 1.00배 |
| clock이 아직 쓰지 않은 page를 내보냄 | 다시 가져온 page 1,230개 (FIFO는 1,010개) | 439개 |
| 여러 프로세스가 동시에 swap하면 데이터가 섞임 | 틀린 page 18개 | 0개 |
| 디스크로 나간 mmap page의 내용이 사라짐 | `fork()`한 자식에서 100개 중 100개가 틀림 | 0개 |
| `munmap()` 없이 끝나거나 `exec()`하면 커널이 멈춤 | `panic: freewalk: leaf` | 정상 종료 |
| `wait()`나 pipe가 디스크로 나간 page를 쓰면 커널이 멈춤 | `panic: sched locks` | 정상 동작 |

이 밖에 `getnice(0)`의 반환값, `waitpid()` 중에 kill했을 때의 처리, mmap 영역 배열의 lock도 고쳤습니다.

## 팀

프로젝트 1~4는 2인 팀으로, 프로젝트 5는 수업이 끝난 뒤 박소연이 개인으로 진행했습니다.

- 박소연 ([@so-yeon-333](https://github.com/so-yeon-333))
- 이지섭 ([@ljseop1030](https://github.com/ljseop1030))

이 저장소는 제출한 코드를 프로젝트별로 다시 정리한 것입니다. 개발하면서 남긴 커밋 기록은 [원래 저장소](https://github.com/so-yeon-333/osd-xv6)에 있습니다.

## 핵심 코드

- **EEVDF 스케줄러**: `2-eevdf-scheduler/kernel/proc.c`의 `scheduler()`, `trap.c`의 timer interrupt 처리
- **mmap과 page fault**: `3-virtual-memory/kernel/vm.c`
- **Swap과 clock 알고리즘**: `4-page-replacement/kernel/swap.c`, `lru.c`

## 실행 방법

RISC-V 컴파일러와 QEMU가 필요합니다. Ubuntu에서는 다음과 같이 설치합니다.

```sh
sudo apt install make gcc-riscv64-unknown-elf qemu-system-misc
```

폴더로 들어가 실행하면 xv6 shell이 뜹니다. 끝낼 때는 `Ctrl-a`를 누른 다음 `x`를 누릅니다.

```sh
cd 2-eevdf-scheduler
make qemu
```

xv6 shell에서 테스트를 실행할 수 있습니다.

| 프로젝트 | 명령 | 확인하는 것 |
| --- | --- | --- |
| 1 | `mytest` | system call 5개의 정상·오류 상황 25가지 |
| 2 | `tni`, `tcfs`, `tnw`, `tvr` | nice 상속, 공평한 분배, 가중치, sleep 후 처리 |
| 3 | `pa3_test 1` ~ `pa3_test 3` | anonymous·file mapping, fork, 메모리 반납 |
| 4 | `pa4_test 1` ~ `pa4_test 4` | swap 후 데이터 보존, 메모리 부족 처리 |
| 5 | `nice_test` | CPU를 가중치대로 나누는지 |
| 5 | `clock_test` | 자주 쓰는 page를 지키는지 (`make FIFO=1 qemu`로 FIFO와 비교) |
| 5 | `swap_test` | 여러 프로세스가 동시에 swap해도 데이터가 유지되는지 |
| 5 | `mmap_test` | mmap을 swap, fork, exit, exec과 함께 쓰는 경우 |
| 5 | `proc_test` | `getnice`, `setnice`, `waitpid`의 빠진 경우 |

## 알려진 한계

- 프로젝트 2~5는 과제 설정에 맞춰 CPU 1개에서 동작합니다. 여러 개로 실행하면 부팅 중에 panic이 발생합니다.
- 파일을 연결한 mmap 영역에 쓴 값은 원래 파일에 저장되지 않습니다.
- 프로젝트 4부터는 swap이 일어나도록 메모리를 4.5MB로 줄였기 때문에, xv6의 기본 테스트 중 큰 메모리가 필요한 `sbrkmuch`는 통과하지 못합니다.

## AI 사용

코드 일부를 작성하고 오류의 원인을 찾는 과정에서 Claude의 도움을 받았습니다.

<details>
<summary>도움받은 부분 보기</summary>

| 프로젝트 | 도움받은 부분 |
| --- | --- |
| 1 | `ps()`, `meminfo()`, `waitpid()`, `allocproc()`의 nice 초기화, 테스트 환경 설정 |
| 2 | `nice_to_weight` 배열의 link 오류, `ps()`의 출력 형식 |
| 3 | `mmap()`이 실패했을 때 되돌리기, `mmap_fault()`의 권한 확인, `munmap()`, `mmap_copy()` |
| 4 | `swap.c`와 `lru.c`의 초안, 커널에 연결하는 부분(`kalloc()`, `mappages()`, `uvmunmap()`, `uvmcopy()`, `struct page`), 오류의 원인을 찾고 고치기(`allocproc()`, `kfork()`, `usertrap()`, `vmfault()`, `uvmclear()`) |
| 5 | 문제 찾기, 재현 테스트, 수정 코드 작성 전반 |

</details>

## 출처와 라이선스

원본 xv6는 MIT에서 만들었고 [MIT License](LICENSE)를 따릅니다. 원래 있던 주석은 영어 그대로 두고, 추가한 코드에는 한국어로 주석을 달았습니다. 프로젝트 4의 `swap.c`와 `lru.c`는 수업에서 받은 뼈대 코드에 이어서 구현했습니다. `mytest.c`는 수업 예시를 바탕으로 테스트를 늘린 것이고, 나머지 프로젝트 테스트(`tni`, `tcfs`, `tnw`, `tvr`, `pa3_test`, `pa4_test`)는 수업에서 받은 것입니다. 프로젝트 5의 테스트는 새로 만들었습니다.
