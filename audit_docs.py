from pathlib import Path
import re

docs_dir = Path('docs')
issues = {}

for md_file in sorted(docs_dir.rglob('*.md')):
    if 'README' in str(md_file):
        continue
    try:
        content = md_file.read_text(encoding='utf-8', errors='replace')
    except:
        continue
    
    rel_path = md_file.relative_to(docs_dir)
    file_issues = []
    
    # Check for very long paragraphs (>500 chars)
    paragraphs = re.split(r'\n\s*\n', content)
    long_paras = [p for p in paragraphs if len(p) > 500 and not p.strip().startswith('```') and not p.strip().startswith('|')]
    if long_paras:
        file_issues.append(f'{len(long_paras)} long paragraphs (>500 chars)')
    
    # Check for tables with very long cells (>200 chars)
    table_matches = re.findall(r'\|[^|]+\|', content)
    long_cells = sum(1 for m in table_matches if len(m) > 300)
    if long_cells > 5:
        file_issues.append(f'{long_cells} table rows with long cells (>300 chars)')
    
    # Check for inconsistent heading hierarchy
    headings = re.findall(r'^(#{1,4})\s+(.+)$', content, re.MULTILINE)
    h_levels = [len(h[0]) for h in headings]
    if h_levels:
        for i in range(1, len(h_levels)):
            if h_levels[i] > h_levels[i-1] + 1:
                file_issues.append(f'Heading level jump: {h_levels[i-1]} -> {h_levels[i]}')
    
    # Check for potentially broken links
    # Only match markdown links with valid-looking targets (relative paths, anchors, or URLs)
    links = re.findall(r'\[([^\]]+)\]\(([^)]+)\)', content)
    broken = 0
    for link_text, link_target in links:
        # Skip anchors, absolute URLs, and obvious non-paths (containing spaces, ::, <, >, etc.)
        if (link_target.startswith('#') or '://' in link_target or 
            ' ' in link_target or '::' in link_target or 
            link_target.startswith('<') or link_target.startswith('>') or
            link_target.startswith('(') or '\\' in link_target):
            continue
        # Strip anchor fragment for file existence check
        target_no_anchor = link_target.split('#')[0]
        if not target_no_anchor:
            continue
        # Resolve relative to docs directory
        base_dir = docs_dir / Path(str(rel_path).replace(rel_path.name, ''))
        target_path = (base_dir / target_no_anchor).resolve()
        if not target_path.exists():
            broken += 1
    if broken > 0:
        file_issues.append(f'{broken} potentially broken relative links')
    
    # Check for excessive horizontal rules (higher threshold - --- used as section separators)
    hr_count = content.count('---')
    is_roadmap = 'roadmap' in str(rel_path) or 'benchmark' in str(rel_path)
    is_design = 'design' in str(rel_path) or 'assets' in str(rel_path)
    if is_roadmap:
        threshold = 250
    elif is_design:
        threshold = 80
    else:
        threshold = 30
    if hr_count > threshold:
        file_issues.append(f'{hr_count} horizontal rules (may be excessive, threshold={threshold})')
    
    if file_issues:
        issues[str(rel_path)] = file_issues

for path, file_issues in sorted(issues.items()):
    print(f'{path}:')
    for issue in file_issues:
        print(f'  - {issue}')

print(f'\nTotal files with issues: {len(issues)}')