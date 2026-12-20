# План миграции CPM3X

Принята пользовательская спецификация `filesystem-architecture.md`, версия 0.1.
Последовательность сохраняет работающий hosted backend и нативный BDOS.

1. Завершить нативные интерфейсы CP/M: цепочка RSX, оставшиеся утилиты,
   тесты режимов BDOS/CCP; не выдавать сохранение байтов старой TPA за native SAVE.
2. Развить текущий общий файловый API в VFS: логические тома, cwd каждого
   процесса/диска, нативная иерархия A:/System, object/handle/descriptor,
   component-wise lookup, ссылки, границы root, mount namespace, credentials.
   Hosted и ext4 остаются отдельными backend. POSIX не дублирует данные.
3. Перенести модель исполнения MP/M I/II: процессы, планирование потоков,
   ожидания событий, очереди, mutex/priority inheritance, lifecycle/join,
   независимый файловый контекст процесса. Планировщик C99, context-switch и
   IRQ/таймер — архитектурный порт. MMU/SMP — отдельные уровни реализации.
4. Выделить POSIX-подсистему поверх VFS/планировщика. Виртуальные /etc, /usr,
   /var и OpenRC aliases следуют спецификации; UID/GID проверяются в VFS.
   USER areas — историческая совместимость, не аутентификация.
5. libc: самостоятельный target sysroot, без заголовков и syscalls Linux.
   Newlib выбран как первый реальный libc provider. Дизайн liteos используется
   как пример разделения backend/runtime/tests; его Zephyr POSIX и незавершённая
   glibc не считаются готовыми независимыми портами CPM3X.
6. GCC/binutils: cross compiler, target runtime и CRT; затем нативные compiler,
   assembler и linker, запускаемые внутри CPM3X. Успешная сборка ядра GCC хоста
   не является переносом GCC в CPM3X.
7. BIOS/UEFI ISO: GRUB 2 / Multiboot2, x86_64 startup, память, консоль, ext4 system image,
   загрузка и тестирование обеих firmware в QEMU. Установка на диск и драйверы
   реального оборудования проверяются отдельно. ISO не загружает ядро Linux.

Отдельные зависимости и инструменты собираются параллельно с миграцией, но
каждая возможность отмечается реализованной только после исполняемых тестов.
Новые networking/CP/NET, OpenRC, IPFilter и desktop-фазы не заменяют эти основы.

Источники для сверки MP/M:
`mpm_I/02/proces.lit`, `mpm_I/03/xdos.asm`, `mpm_I/03/flag.asm`,
`mpm_I/03/queue.asm`, `mpm_II/LITs/proces.lit`, `mpm_II/nucleus/xdos.asm`,
`mpm_II/nucleus/bnkxdos.asm`, `mpm_II/nucleus/flag.asm`.

Проверенный текущий этап: нативная RSX-цепочка, cwd/INITDIR и наследование
файлового контекста, cooperative MP/M-like tasks с отдельными ABI-портами,
target-newlib и собственный x86_64 GRUB BIOS/UEFI ISO. Многопользовательская
защита, полный VFS/POSIX и GCC остаются незавершёнными задачами, не заглушками
с фиктивным успехом. QEMU используется только как виртуальное оборудование.


Проверка после завершения POSIX: собрать BusyBox под собственный ABI CPM3X и
наш target libc/sysroot, затем выполнить файловые applets и shell с
перенаправлениями, pipes и процессами внутри самостоятельного ядра в QEMU.
Linux BusyBox, исполняемый хостом, не считается портом или успешной приёмкой.

Этап файловых дескрипторов: таблица на контекст, общие open descriptions для
dup/dup2, независимые offsets для open, CLOEXEC, umask, seek/truncate, реальные
inode metadata и подключение target-newlib stdio к VFS/ext4. Уточнённые границы
этого этапа и оставшиеся POSIX-вызовы описаны в `posix.md`. Опциональная cpm_newlib_attach_scheduler binding
переключает контекст процесса и newlib reent; остальные глобальные состояния
libc и блокировки ещё требуют доработки.

Этап POSIX namespace: виртуальные /, /usr, /var, /volumes, стандартные и OpenRC
отображения на нативные inode, component-wise links/.., отдельный cwd и umask,
stat/lstat, mkdir/chmod, opendir/readdir/dirfd и динамический dirent в newlib.
Проверяется в собственном ядре QEMU, включая виртуальное имя тома 400 байт.
Замена rename, unlink/open с orphan recovery ext4 и базовые UID/GID DAC checks
реализованы. Inode-anchored cwd, исполняемый процессный ABI, сигналы и терминалы
ещё обязательны до приёмки BusyBox; полный POSIX не объявлен.

O_APPEND и F_GETFL/F_SETFL: флаг общий для dup aliases, отдельный для open;
дописыванию не мешает lseek. Hosted использует атомарный O_APPEND write ОС,
тест трёх писателей проверяет 600 записей. Самостоятельное ядро проверяет эти
вызовы через newlib/ext4 в текущем serialized/cooperative режиме.
