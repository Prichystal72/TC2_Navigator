"""Builds the PDF user guides from the text guides and the screenshots in img/.

Run:  python docs/make_pdf.py   (needs: pip install reportlab)
"""
import os
import re
from xml.sax.saxutils import escape

from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.units import mm
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import HRFlowable, Image, KeepTogether, Paragraph, SimpleDocTemplate

DOCS = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(os.environ.get("WINDIR", r"C:\Windows"), "Fonts")

for name, file in (("Arial", "arial.ttf"), ("Arial-Bold", "arialbd.ttf"), ("Mono", "consola.ttf")):
    pdfmetrics.registerFont(TTFont(name, os.path.join(FONTS, file)))
pdfmetrics.registerFontFamily("Arial", normal="Arial", bold="Arial-Bold")

BODY = ParagraphStyle("body", fontName="Arial", fontSize=10, leading=14, spaceAfter=4)
ITEM = ParagraphStyle("item", parent=BODY, leftIndent=14, bulletIndent=4, spaceAfter=2)
H1 = ParagraphStyle("h1", fontName="Arial-Bold", fontSize=17, leading=22, spaceAfter=10)
H2 = ParagraphStyle("h2", fontName="Arial-Bold", fontSize=12.5, leading=16, spaceBefore=8, spaceAfter=6)

GUIDES = [
    ("TC2 Navigator - Návod k použití", "## Řešení problémů", "Obrázky", [
        ("1-before", "Otevřená je FB_Gripper, strom je sbalený."),
        ("2-after", "Po Ctrl+Shift+A je unita ve stromu označená."),
        ("3-search", "Globální hledání (Ctrl+Shift+F)."),
        ("4-results", "Nálezy v okně zpráv."),
        ("5-jump", "Po dvojkliku na nález je unita otevřená a označená."),
        ("8-find", "Hledání ve stromu (Ctrl+Shift+S)."),
        ("10-sfc-code", "SFC: Ctrl+Shift+W otevře kód označeného kroku."),
        ("11-sfc-back", "SFC: dalším Ctrl+Shift+W jsi zpět na krabičce v grafu."),
        ("6-settings", "Nastavení klávesových zkratek."),
    ]),
    ("TC2 Navigator - User Guide", "## Troubleshooting", "Screenshots", [
        ("1-before", "FB_Gripper is open, the tree is collapsed."),
        ("2-after", "After Ctrl+Shift+A the unit is selected in the tree."),
        ("3-search", "Global search (Ctrl+Shift+F)."),
        ("4-results", "Hits in the message window."),
        ("5-jump", "After a double-click on a hit the unit is open and selected."),
        ("8-find", "Find in the project tree (Ctrl+Shift+S)."),
        ("10-sfc-code", "SFC: Ctrl+Shift+W opens the code of the selected step."),
        ("11-sfc-back", "SFC: Ctrl+Shift+W again returns to the box in the chart."),
        ("6-settings", "Keyboard shortcut settings."),
    ]),
]


def inline(text):
    return re.sub(r"`([^`]*)`", r'<font name="Mono">\1</font>', escape(text))


def text_story(path):
    """Very small Markdown subset: headings, ---, lists (with continuation lines), paragraphs."""
    story, buf, style, bullet = [], [], BODY, None

    def flush():
        nonlocal buf, style, bullet
        if buf:
            story.append(Paragraph(inline(" ".join(buf)), style, bulletText=bullet))
        buf, style, bullet = [], BODY, None

    with open(path, encoding="utf-8-sig") as f:
        for line in f.read().splitlines():
            s = line.strip()
            item = re.match(r"(-|\d+\.)\s+(.*)", line)
            if not s:
                flush()
            elif s.startswith("## "):
                flush()
                story.append(Paragraph(inline(s[3:]), H2))
            elif s.startswith("# "):
                flush()
                story.append(Paragraph(inline(s[2:]), H1))
            elif s == "---":
                flush()
                story.append(HRFlowable(width="100%", thickness=0.5, spaceBefore=4, spaceAfter=2))
            elif item:
                flush()
                style, bullet = ITEM, "•" if item.group(1) == "-" else item.group(1)
                buf = [item.group(2)]
            else:
                buf.append(s)
    flush()
    return story


def picture(name, caption, width):
    img = Image(os.path.join(DOCS, "img", name + ".png"))
    scale = min(1.0, width / img.imageWidth, (95 * mm) / img.imageHeight)
    img.drawWidth, img.drawHeight = img.imageWidth * scale, img.imageHeight * scale
    return KeepTogether([Paragraph(inline(caption), BODY), img])


for title, _, pictures_title, pictures in GUIDES:
    out = os.path.join(DOCS, title + ".pdf")
    doc = SimpleDocTemplate(out, pagesize=A4, title=title, author="TC2 Navigator",
                            leftMargin=18 * mm, rightMargin=18 * mm, topMargin=16 * mm, bottomMargin=16 * mm)
    story = text_story(os.path.join(DOCS, title + ".txt"))
    story.append(Paragraph(pictures_title, H2))
    story += [picture(n, c, doc.width) for n, c in pictures]
    doc.build(story)
    print("OK", out)
