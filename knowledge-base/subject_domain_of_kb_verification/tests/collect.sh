   #!/bin/bash

   # Директория для обхода (по умолчанию текущая, если аргумент не передан)
   TARGET_DIR="${1:-.}"
   OUTPUT_FILE="all_files_content.txt"

   # Очищаем выходной файл
   > "$OUTPUT_FILE"

   echo "Начинаю сбор содержимого из: $TARGET_DIR"
   echo "Результат сохраняется в: $OUTPUT_FILE"
   echo "----------------------------------------"

   count=0

   # Ищем файлы, исключая .git, build, __pycache__, venv, node_modules
   find "$TARGET_DIR" -type f \
       -not -path "*/\.git/*" \
       -not -path "*/build/*" \
       -not -path "*/__pycache__/*" \
       -not -path "*/.venv/*" \
       -not -path "*/venv/*" \
       -not -path "*/node_modules/*" \
       -print0 | while IFS= read -r -d '' filepath; do
       
       # Проверяем, является ли файл текстовым (чтобы не писать бинарники в txt)
       if file -b --mime-type "$filepath" | grep -q '^text/'; then
           echo "========================================================" >> "$OUTPUT_FILE"
           echo "FILE: $filepath" >> "$OUTPUT_FILE"
           echo "========================================================" >> "$OUTPUT_FILE"
           cat "$filepath" >> "$OUTPUT_FILE"
           echo -e "\n\n" >> "$OUTPUT_FILE"
           
           ((count++))
           echo "[OK] $filepath"
       else
           echo "[SKIP] Бинарный файл: $filepath"
       fi
   done

   echo "----------------------------------------"
