# Процессы и потоки

`kernel/task.c` — собственное C99-ядро кооперативного планировщика. Идеи MP/M I/II
(ready, delay/event wait, priority, process descriptor) перенесены в нативные
структуры без 8080-адресов, bank switching, фиксированных массивов и 8-символьных
имён как внутреннего ограничения. Исходники MP/M сохранены отдельно для сверки.

API — `include/cpm3x_task.h`. Процессы имеют разные cpm_context, копии таблиц
дисков, cwd, программной защиты от записи, USER area и clock shift; UID/GID
теперь включают real/effective/saved IDs и дополнительные группы. VFS проверяет
DAC для прохода по каталогам, открытия, изменения имён и владельцев inode.
Это **не законченная система изоляции**: процессы пока разделяют память ядра.
USER не используется как способ входа или повышения привилегий.

Потоки получают отдельные стеки и состояния READY/RUNNING/SLEEPING,
WAIT_MUTEX/WAIT_SEMAPHORE/WAIT_JOIN/WAIT_IO/ZOMBIE. Планирование — приоритеты с round-robin
при равенстве. Есть join/reap, sleep на счётчике ticks, семафоры, mutex,
наследование приоритета, обнаружение циклов ожидания и состояние owner-dead
с явным mutex_consistent. Выход потока не освобождает его текущий стек; память
освобождает join после переключения на другой стек.

`cpm_scheduler_tick` будит ожидающие потоки. Это пока не аппаратное timer IRQ и
не вытесняющая многозадачность. Нет SMP, cancellation, POSIX pthread ABI и
полной потокобезопасной libc/VFS. Эти ограничения нельзя подменять сообщением
«MP/M полностью перенесена».

## Минимальный ASM

- `ports/context.c` — C-конструирование начального ABI frame.
- `ports/x86_64/context.S` — SysV AMD64, GPR и FXSAVE/FXRSTOR.
- `ports/x86_32/context.S` — SysV i386, SSE или x87; возможен профиль NO_FPU.
- `ports/arm32/context.S` — AAPCS ARM/Thumb-2, VFP при соответствующем ABI.
- `ports/arm64/context.S` — AAPCS64, callee-saved GPR/FP и FPCR/FPSR.
- `ports/riscv/context.S` — RV32/RV64, integer/FP ABI и FCSR при наличии F.

Функции имеют одинаковые C-интерфейсы. ASM не содержит файлового API,
планирования, BDOS, правил прав доступа и POSIX. Это кооперативные ABI frames,
не полные аппаратные exception frames: вытеснение потребует отдельного IRQ
входа и сохранения дополнительного архитектурного состояния.

В PC startup ASM остались только установка стека, специальные регистры и
переход в long mode. Даже построение начальных page tables — C
(`boot/x86_64/paging.c`). IN/OUT/HLT вынесены в `ports/x86_64/io.S`.

## Проверки

`tests/test_tasks.c` выполняется с hosted ucontext provider и с настоящим
нативным x86_64 provider. Проверяются отдельные стеки, round-robin, разные
контексты процессов, join, ожидания, priority inheritance, owner death и
независимые floating-point rounding modes. Hosted provider не используется
в самостоятельно загружаемом ядре.

`tools/check-context-ports.sh` проверяет компиляцию всех перечисленных портов,
ARM/Thumb-2 и нескольких floating-point ABI. Это ещё не доказательство
исполнения каждого порта на плате. В QEMU PC ISO исполняется native provider.
