from pathlib import Path
import re

content = Path('docs/design/02-components/renderer.md').read_text(encoding='utf-8')
hr_count = content.count('---')
print(f'Horizontal rules: {hr_count}')

# Check for broken links
links = re.findall(r'\[([^\]]+)\]\(([^)]+)\)', content)
broken = 0
for link_text, link_target in links:
    if link_target.startswith('#') or '://' in link_target:
        continue
    from pathlib import Path as P
    target_path = (P('docs/design/02-components') / link_target).resolve()
    if not target_path.exists():
        print(f'BROKEN: {link_text} -> {link_target}')
        broken += 1
print(f'Broken links: {broken}')

# Long paragraphs
paragraphs = re.split(r'\n\s*\n', content)
long_paras = [p for p in paragraphs if len(p) > 500 and not p.strip().startswith('```') and not p.strip().startswith('|')]
print(f'Long paragraphs: {len(long_paras)}')