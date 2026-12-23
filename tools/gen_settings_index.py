#!/usr/bin/env python3
# Makes src/settings_index.inc: every setting's label, with its page, section and the words around it
# (its help text, its choices), for the search in Settings. Read straight from DrawSettings() in main.cpp,
# so it follows the code. build.sh runs this before compiling.
import re, os
src = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src')
s = open(os.path.join(src, 'main.cpp'), encoding='utf-8').read()
a = s.index('static void DrawSettings() {'); b = s.index('// While recording: a red bar at the top')
reg = s[a:b]
L = r'((?:\s*"(?:[^"\\]|\\.)*")+)'
def text(g): return ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', g)).replace('\\n', ' ').replace('\\"', "'").replace('\\\\', '\\')
tok = re.compile(
    r'(?P<page>SetPage\((PG_[A-Z]+)\))'
    r'|(?P<sec>SectionLabel\(' + L + r')'
    r'|(?P<w>(?:ImGui::(?:Checkbox|Combo|RadioButton|SliderInt|SliderFloat|Button|SmallButton|InputText|InputTextWithHint|InputInt|TreeNode|ColorEdit3|DragFloat|DragInt)|AccentButton|DangerButton)\(' + L + r')'
    r'|(?P<help>(?:HelpTip|Explain|ImGui::TextDisabled|ImGui::TextWrapped|ImGui::SetTooltip)\(' + L + r')'
    r'|(?P<arr>static const char\* \w+\[\] = \{([^}]*)\})')
rows, page, section, pending = [], None, '', ''
for m in tok.finditer(reg):
    if m.group('page'): page, section = m.group(2), ''; continue
    if not page: continue
    if m.group('sec'):
        section = text(m.group(4)); rows.append([page, section, section.capitalize(), '']); continue
    if m.group('w'):
        t = text(m.group(6)).split('##')[0].strip()
        if len(t) < 3 or '%' in t: continue
        rows.append([page, section, t, pending]); pending = ''; continue
    if m.group('help'):
        if rows and rows[-1][0] == page: rows[-1][3] += ' ' + text(m.group(8))
        continue
    if m.group('arr'): pending += ' ' + ' / '.join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(10)))
seen, out = set(), []
for r in rows:
    k = (r[0], r[1], r[2])
    if k in seen: continue
    seen.add(k); out.append(r)
def c(x): return x.replace('\\', '\\\\').replace('"', '\\"').strip()
with open(os.path.join(src, 'settings_index.inc'), 'w', encoding='utf-8') as f:
    f.write('// made by tools/gen_settings_index.py - do not edit\nstatic const SetIndexEntry kSetIndex[] = {\n')
    for p, sec, t, kw in out: f.write('    {%s, "%s", "%s", "%s"},\n' % (p, c(sec), c(t), c(kw)[:600]))
    f.write('};\n')
print('settings index:', len(out), 'entries')
