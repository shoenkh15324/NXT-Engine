from pathlib import Path
import re

content = Path('docs/design/02-components/renderer.md').read_text(encoding='utf-8')

# Long paragraphs
paragraphs = re.split(r'\n\s*\n', content)
long_paras = [p for p in paragraphs if len(p) > 500 and not p.strip().startswith('```') and not p.strip().startswith('|')]
print(f'Long paragraphs: {len(long_paras)}')
for i, p in enumerate(long_paras):
    print(f'  Para {i+1}: {len(p)} chars - {p[:150]}...')
    print()