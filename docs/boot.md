# Самостоятельная загрузка CPM3X

Текущий ISO запускает **собственное ядро CPM3X**, без Linux, initramfs Linux,
системных вызовов Linux и libc хоста. Загрузчик — GRUB 2 / Multiboot2.
Пока реализован PC-порт x86_64. Остальные архитектуры имеют отдельные порты
контекста потоков; это ещё не готовые загрузочные образы для них.

## Сборка

Все зависимости находятся в vendor и закреплены в `docs/dependencies.json`.
Внешний bootloader и инструменты собираются внутри build-tools, без установки
в системные каталоги. Нужны GCC/binutils, CMake, make, Python 3, flex, bison,
freetype development headers, mkfs.ext4. Корпус системы — C99; только вход CPU,
специальные инструкции и переключение контекста находятся в arch ASM.

```sh
tools/build-newlib.sh
tools/build-boot-tools.sh
tools/build-iso.sh
```

Результаты:

- `build-system/CPM3X.ELF` — статически связанное ядро, без dynamic loader.
- `build-system/CPM3X.iso` — один ISO с загрузкой BIOS и UEFI.
- `build-system/System.ext4` — начальный системный том.
- `build-system/sysroot/x86_64-elf/` — target-newlib, libc.a/libm.a и заголовки.

Система находится внутри ext4-модуля: `A:/System`, `A:/Users`, `A:/Temp` и
остальные каталоги принятой спецификации. GRUB читает ядро из System/Kernel,
свою конфигурацию — из System/Boot/GRUB. `/boot/grub` на ISO — только служебные
данные загрузчика; они не создают POSIX FHS внутри системного тома.

## QEMU: BIOS

```sh
qemu-system-x86_64 -machine pc,accel=tcg -m 256 \
  -cdrom build-system/CPM3X.iso -serial stdio -monitor none
```

Графический framebuffer и COM1 получают одинаковый вывод. Есть начальный
PS/2-ввод; USB-клавиатуры и другие драйверы устройств пока не реализованы.
Для headless режима добавьте `-display none`. KVM и root не требуются.

## QEMU: UEFI

Для OVMF нужны подходящие друг к другу CODE/VARS из одного выпуска. Тест
копирует VARS во временный файл, не меняет шаблон прошивки и не пишет на
накопители хоста.

```sh
OVMF_CODE=/path/to/OVMF_CODE.4m.fd \
OVMF_VARS=/path/to/OVMF_VARS.4m.fd \
python3 tests/boot.py build-system/CPM3X.iso
```

Тест сам запускает BIOS и UEFI. При необходимости задайте `QEMU` и
`QEMU_FIRMWARE_DIR`; `LD_LIBRARY_PATH` нужен только для нестандартного локального
дистрибутива QEMU. QMP использует локальный UNIX-сокет для снимка экрана.

Проверяются: вход в наше ядро, newlib malloc/realloc/strtod/stdio/gettimeofday64,
переключение двух реальных стеков, запуск CCP, PWD/DATE, запись и повторное
чтение файла ext4, установка даты 2100 и timestamps, корректная остановка.
Логи и снимки экрана: `build-system/boot-bios.log/.png`, `boot-uefi.log/.png`.
Это тест собственного ядра в виртуальном оборудовании, а не зависимость
системы от эмулятора или Linux.

## Время и ограничения прошивки

BIOS проверяется с аппаратными RTC 2100 года, UEFI — с RTC 2040 года;
в обоих случаях дополнительно устанавливается и читается дата 2100 года.
PC-драйвер умеет читать/устанавливать CMOS, включая century, 12/24h и BCD/binary.
Адрес century берётся из проверенных ACPI RSDP/RSDT/XSDT/FADT, а не угадывается
для записи в произвольную CMOS-ячейку. Без этого объявления прошивки аппаратная
установка даты не включается; сохраняется процессный clock fallback.
newlib time_t/off_t проверяются при компиляции на размер не менее 64 бит.

В использованной OVMF 202411 входная дата 2100 изменилась на 2000 **до входа в
CPM3X**: прочитаны year=00, century=20. У EDK2 существует настройка
[PcdMaximalValidYear](https://github.com/tianocore/edk2/blob/edk2-stable202411/PcAtChipsetPkg/PcAtChipsetPkg.dec),
влияющая на допустимый диапазон firmware RTC. Ядро не угадывает потерянный век;
после старта DATE может установить аппаратные часы и century самостоятельно.
Наблюдение не скрыто заменой 2100 на ожидаемый 2000 в тесте календаря.

## Что пока не готово

- ext4-модуль загружается в RAM: изменения теряются при выключении. Драйверов
  постоянных SATA/NVMe/virtio-накопителей и установки на диск ещё нет.
- Bootstrap отображает первые 4 GiB; heap использует один доступный участок
  карты памяти. Полноценный физический/виртуальный memory manager ещё нужен.
- Пока нет пользовательских address spaces, ring transitions, SMP, безопасной
  загрузки сторонних ELF, timer preemption и полного POSIX/process ABI.
- Native `.COM` из hosted-сборки не объявляются совместимыми с этим ядром:
  для ядра используется отдельный ELF64/x86_64 loader/ABI. В ISO работают
  встроенные C-утилиты и отдельный native BusyBox; см. `busybox.md`.
- Secure Boot и поддержка всего оборудования реальных ПК не заявляются.

Работающий ISO — проверенный этап разработки, а не заявление о полном переносе
CP/M, POSIX, GCC, современной многопользовательской защиты или всех платформ.

Файловый probe target-newlib выполняет open/read/write, dup с общим offset,
fcntl CLOEXEC, sparse seek/write >4 GiB, fstat с реальными inode metadata,
ftruncate/fsync и stdio над ext4. Проверяется errno прямых вызовов и смещение
часов контекста через gettimeofday. Подробные границы — в `posix.md`.
Сборка ядра сверяет fingerprint ABI-заголовков установленного sysroot и при
необходимости пересобирает target-newlib; inode/dev_t имеют 64 бита, UID/GID — 32.

POSIX-пробник newlib проверяет /bin и /usr/bin как один inode, mkdir/chdir/getcwd,
symlink/readlink/stat/lstat, hard links и каталоги с настоящими fd. В отдельном
временном контексте readdir проверяется на виртуальном имени тома 400 байт.
Нативный образ не создаёт физические /etc или /usr. Исправлен ext4 rmdir:
удаляется только пустой каталог, без рекурсивного удаления содержимого.
