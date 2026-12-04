#!/bin/sh
# Звіт про пам'ять прошивки (методичка ЛР3, §5.4). Запуск: make mem-report
# Потребує зібраної прошивки (make build).
B=firmware/build
ELF=$B/firmware.elf
[ -f "$ELF" ] || { echo "[ERR] $ELF не знайдено — спершу make build"; exit 1; }

echo "=== FW git: $(git -c safe.directory='*' rev-parse --short HEAD 2>/dev/null) ==="
echo
echo "=== 1. Регіони пам'яті (як --print-memory-usage) ==="
arm-none-eabi-size "$ELF"
echo
echo "=== 2. Секції ==="
arm-none-eabi-size -A "$ELF" | grep -E '^\.(isr_vector|text|rodata|data|bss|_user_heap_stack)|^section|^Total'
echo
echo "=== 3. Модулі (об'єктні файли, верхня оцінка через --gc-sections), 15 найбільших за dec ==="
arm-none-eabi-size $B/*.o | sort -n -k4 | tail -15
echo
echo "=== 4. Найбільші символи (усі) ==="
arm-none-eabi-nm --size-sort -S --radix=d "$ELF" | tail -20
echo
echo "=== 5. Найбільші змінні в RAM (.bss / .data) ==="
arm-none-eabi-nm --size-sort -S --radix=d "$ELF" | grep -E ' [bBdD] ' | tail -10
echo
echo "=== 6. Статична оцінка стека (-fstack-usage), 15 найбільших кадрів ==="
cat $B/*.su | sort -t"$(printf '\t')" -k2 -n | tail -15
echo
echo "=== 7. Heap: чи потрапили malloc / _sbrk у прошивку (після --gc-sections) ==="
if arm-none-eabi-nm "$ELF" | grep -qE ' (_malloc_r|malloc|_sbrk)$'; then
  arm-none-eabi-nm -S --radix=d "$ELF" | grep -E ' (_malloc_r|malloc|_sbrk|_free_r)$'
  echo "HEAP: функції виділення пам'яті присутні у прошивці"
  echo "--- хто посилається на _malloc_r (таблиця перехресних посилань map-файла) ---"
  grep -A6 -E '^_malloc_r[[:space:]]' $B/firmware.map | head -8
else
  echo "HEAP: malloc/_sbrk у прошивці відсутні — heap не використовується"
fi