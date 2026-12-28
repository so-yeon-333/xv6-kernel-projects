# xv6 Kernel Projects

교육용 운영체제 [xv6-riscv](https://github.com/mit-pdos/xv6-riscv)의 커널을 직접 고치면서 system call, 스케줄러, 가상 메모리, 페이지 교체를 구현한 프로젝트입니다. 서울과학기술대학교 Operating System Design 수업(2026년 1학기)에서 진행했습니다.

| 프로젝트 | 구현한 것 | 바뀐 코드 |
| --- | --- | --- |
| [1. System calls](1-system-calls) | `getnice`, `setnice`, `ps`, `meminfo`, `waitpid` | [커밋 보기](../../commit/ef22027) |
| [2. EEVDF scheduler](2-eevdf-scheduler) | Round Robin을 리눅스의 EEVDF 방식으로 교체 | [커밋 보기](../../commit/beb9ace) |
| [3. Virtual memory](3-virtual-memory) | `mmap`, `munmap`, `freemem`, page fault 처리 | [커밋 보기](../../commit/2fa743e) |
| [4. Page replacement](4-page-replacement) | swap in/out, clock 알고리즘 | [커밋 보기](../../commit/60a4071) |

각 폴더는 이전 프로젝트를 이어받은 완성본이라 따로 빌드할 수 있습니다. **바뀐 코드**를 누르면 그 프로젝트에서 추가하고 고친 부분만 볼 수 있습니다.

## 팀

프로젝트 1~4는 2인 팀으로 진행했습니다.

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

## 알려진 한계

- 프로젝트 2의 vruntime 계산은 정수 나눗셈이라 nice 0~19에서 증가량이 0이 됩니다. 그래서 가중치만큼 정확하게 CPU를 나누지 못합니다.
- 프로젝트 2~4는 과제 설정에 맞춰 CPU 1개에서 동작합니다. 여러 개로 실행하면 부팅 중에 panic이 발생합니다.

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

</details>

## 출처와 라이선스

원본 xv6는 MIT에서 만들었고 [MIT License](LICENSE)를 따릅니다. 원래 있던 주석은 영어 그대로 두고, 추가한 코드에는 한국어로 주석을 달았습니다. 프로젝트 4의 `swap.c`와 `lru.c`는 수업에서 받은 뼈대 코드에 이어서 구현했습니다. `mytest.c`는 수업 예시를 바탕으로 테스트를 늘린 것이고, 나머지 프로젝트 테스트(`tni`, `tcfs`, `tnw`, `tvr`, `pa3_test`, `pa4_test`)는 수업에서 받은 것입니다.
