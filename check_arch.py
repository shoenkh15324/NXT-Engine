from pathlib import Path
import re

content = Path('docs/design/01-overview/architecture.md').read_text(encoding='utf-8')
hr_count = content.count('---')
print(f'Horizontal rules: {hr_count}')

# Check for long paragraphs
paragraphs = re.split(r'\n\s*\n', content)
long_paras = [p for p in paragraphs if len(p) > 500 and not p.strip().startswith('```') and not p.strip().startswith('|')]
print(f'Long paragraphs: {len(long_paras)}')
for i, p in enumerate(long_paras):
    print(f'  Para {i+1}: {len(p)} chars - {p[:100]}...')