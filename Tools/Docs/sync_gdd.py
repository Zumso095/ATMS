"""Скачивает дизайн-документы ATMyS из Google Docs в Docs/Design/GDD/docs.

Запуск из корня репозитория:
    python Tools/Docs/sync_gdd.py            обновить копии и показать, что изменилось
    python Tools/Docs/sync_gdd.py --check    только показать, ничего не записывая

Список документов берётся из общего документа-оглавления (INDEX_ID). Новые ссылки
в нём подхватываются сами. Соответствие «документ -> файл» хранится в sources.json.
Нужен только Python 3.10+, вход в Google не требуется.

Код возврата: 0 - всё прочитано, 1 - часть документов прочитать не удалось
(их прежние копии остаются на месте).
"""
import argparse
import difflib
import io
import json
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

INDEX_ID = "14Vy2czbLOyI27Iouo8NpbqCqhCEBhlrkP2AqThKXj_A"
ROOT = Path(__file__).resolve().parents[2]
GDD = ROOT / "Docs" / "Design" / "GDD"
DOCS = GDD / "docs"
SOURCES = GDD / "sources.json"

LINK = re.compile(r"docs\.google\.com/(document|spreadsheets)/d/([\w-]{20,})")
NS = {"m": "http://schemas.openxmlformats.org/spreadsheetml/2006/main"}
REL = "{http://schemas.openxmlformats.org/officeDocument/2006/relationships}id"
TRANSLIT = dict(zip(
    "абвгдеёжзийклмнопрстуфхцчшщъыьэюя",
    "a b v g d e e zh z i y k l m n o p r s t u f h c ch sh sch _ y _ e yu ya".split(" "),
))


def fetch(url, expect):
    """Возвращает (байты, имя файла). Ошибка, если пришло не то, что ждали (например, страница входа)."""
    for attempt in range(3):
        try:
            with urllib.request.urlopen(url, timeout=60) as r:
                kind = r.headers.get_content_type()
                if expect not in kind:
                    raise ValueError(f"вместо документа пришло {kind}: возможно, закрыт доступ по ссылке")
                name = re.search(r"filename\*=UTF-8''([^;]+)", r.headers.get("Content-Disposition", ""))
                return r.read(), urllib.parse.unquote(name.group(1)) if name else ""
        except urllib.error.HTTPError as e:
            if e.code in (401, 403, 404, 410) or attempt == 2:
                raise
        except (urllib.error.URLError, TimeoutError):
            if attempt == 2:
                raise
        time.sleep(3 * (attempt + 1))


def clean_markdown(text):
    text = text.lstrip("\ufeff").replace("\r\n", "\n").replace("\u00a0", " ")
    text = re.sub(r"^\[image\d+\]: <data:.*?>$", "", text, flags=re.M)      # картинки в base64
    text = re.sub(r"!\[[^\]]*\]\[image\d+\]", "[картинка, см. оригинал]", text)
    text = re.sub(r"\\([.\-=+_!~&<>])", r"\1", text)                         # лишнее экранирование
    text = re.sub(r"^#+ *$", "", text, flags=re.M)
    text = "\n".join(line.rstrip() for line in text.split("\n"))
    return re.sub(r"\n{3,}", "\n\n", text).strip() + "\n"


def column(ref):
    n = 0
    for ch in re.match(r"[A-Z]+", ref).group():
        n = n * 26 + ord(ch) - 64
    return n - 1


def sheet_to_markdown(data):
    """Все листы xlsx как таблицы Markdown, без пустых строк и столбцов."""
    book = zipfile.ZipFile(io.BytesIO(data))

    def text_of(node):
        return "".join(t.text or "" for t in node.iter(f"{{{NS['m']}}}t"))

    shared = []
    if "xl/sharedStrings.xml" in book.namelist():
        shared = [text_of(si) for si in ET.fromstring(book.read("xl/sharedStrings.xml")).findall("m:si", NS)]
    targets = {r.get("Id"): r.get("Target") for r in ET.fromstring(book.read("xl/_rels/workbook.xml.rels"))}
    out = []
    for sheet in ET.fromstring(book.read("xl/workbook.xml")).find("m:sheets", NS):
        path = "xl/" + targets[sheet.get(REL)].removeprefix("/xl/")
        rows = []
        for row in ET.fromstring(book.read(path)).iter(f"{{{NS['m']}}}row"):
            cells = {}
            for c in row.findall("m:c", NS):
                value = c.find("m:v", NS)
                if c.get("t") == "s" and value is not None:
                    text = shared[int(value.text)]
                elif c.get("t") == "inlineStr":
                    text = text_of(c)
                else:
                    text = value.text if value is not None and value.text else ""
                text = " ".join(text.split()).replace("|", "\\|")
                if text:
                    cells[column(c.get("r"))] = text
            if cells:
                rows.append(cells)
        if not rows:
            continue
        used = sorted({i for r in rows for i in r})
        lines = ["| " + " | ".join(r.get(i, "") for i in used) + " |" for r in rows]
        lines.insert(1, "|" + "---|" * len(used))
        out.append(f"## Лист «{sheet.get('name')}»\n\n" + "\n".join(lines))
    return "\n\n".join(out) + "\n"


def slug(title):
    name = "".join(TRANSLIT.get(ch, ch) for ch in title.lower())
    name = re.sub(r"[^a-z0-9]+", "-", name.replace("_", "")).strip("-")
    return re.sub(r"^atmys-?", "", name) or "doc"


def load(kind, doc_id):
    base = f"https://docs.google.com/{kind}/d/{doc_id}/export?format="
    if kind == "spreadsheets":
        data, name = fetch(base + "xlsx", "spreadsheetml")
        return sheet_to_markdown(data), name.removesuffix(".xlsx")
    data, name = fetch(base + "md", "markdown")
    return clean_markdown(data.decode("utf-8")), name.removesuffix(".md")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="ничего не записывать")
    args = parser.parse_args()

    sources = json.loads(SOURCES.read_text(encoding="utf-8")) if SOURCES.exists() else {}
    index, _ = load("document", INDEX_ID)
    found = {doc_id: kind for kind, doc_id in LINK.findall(index) if doc_id != INDEX_ID}
    if not found:
        sys.exit("В оглавлении не найдено ни одной ссылки, копии не тронуты.")

    def attempt(item):
        try:
            return item, load(item[1], item[0]), None
        except Exception as e:  # один недоступный документ не должен ронять остальные
            return item, None, e

    with ThreadPoolExecutor(4) as pool:
        results = list(pool.map(attempt, found.items()))

    new, changed, errors, diffs, writes = [], [], [], [], []
    for (doc_id, kind), loaded, error in results:
        entry = sources.get(doc_id)
        url = f"https://docs.google.com/{kind}/d/{doc_id}/edit"
        if error:
            errors.append(f"{entry['title'] if entry else url}: {error}")
            continue
        text, title = loaded
        if entry is None:
            taken = {s["file"] for s in sources.values()}
            file = slug(title) + ".md"
            if file in taken:
                file = f"{slug(title)}-{doc_id[:6].lower()}.md"
            entry = sources[doc_id] = {"file": file, "title": title, "kind": kind}
        elif title:
            entry["title"] = title
        path = DOCS / entry["file"]
        body = f"<!-- Автоматическая копия, руками не править. Оригинал: {url} -->\n\n{text}"
        old = path.read_text(encoding="utf-8") if path.exists() else None
        if old == body:
            continue
        if old and len(body) < len(old) * 0.3:
            errors.append(f"{entry['title']}: текст сократился с {len(old)} до {len(body)} знаков. "
                          f"Копия не обновлена, проверь оригинал: {url}")
            continue
        (changed if old else new).append(f"{entry['title']} -> docs/{entry['file']}")
        writes.append((path, body))
        if old:
            diffs.extend(difflib.unified_diff(old.splitlines(), body.splitlines(),
                                              f"было/{entry['file']}", f"стало/{entry['file']}", lineterm="", n=2))
    removed = [f"{s['title']} -> docs/{s['file']}" for i, s in sources.items() if i not in found]

    if not args.check:
        DOCS.mkdir(parents=True, exist_ok=True)
        for path, body in writes:
            path.write_text(body, encoding="utf-8", newline="\n")
        SOURCES.write_text(json.dumps(sources, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")

    print(f"Документов в оглавлении: {len(found)}. Прочитано: {len(found) - len(errors)}.")
    for name, items in (("Новые", new), ("Изменились", changed),
                        ("Пропали из оглавления (копия оставлена)", removed), ("ОШИБКИ", errors)):
        if items:
            print(f"\n{name}: {len(items)}")
            print("\n".join(f"  - {i}" for i in items))
    if not (new or changed or removed or errors):
        print("Изменений нет.")
    if diffs:
        print("\n" + "\n".join(diffs))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
