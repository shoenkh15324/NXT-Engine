# Documentation Improvement Plan

## Priority 1: Critical Issues (Fix First)

### 1. GETTING_STARTED.md - Heading Hierarchy & Broken Links
- **Issues**: 14 heading level jumps (h1->h3, h1->h4), 9 broken links, 58 horizontal rules
- **Fix**: Restructure heading hierarchy (h1->h2->h3), fix broken links, reduce horizontal rules

### 2. design/01-overview/architecture.md - Broken Links & Long Paragraphs
- **Issues**: 46 broken links, 3 long paragraphs, 2466 Korean matches
- **Fix**: Fix broken links, split long paragraphs, reduce horizontal rules

### 3. design/02-components/renderer.md - Most Issues
- **Issues**: 11 long paragraphs, 4407 Korean matches, 30 broken links, 41 horizontal rules
- **Fix**: Split long paragraphs, fix broken links, reduce horizontal rules

### 4. design/03-sequences/passes/scene-pass.md - Most Issues in Passes
- **Issues**: 9 long paragraphs, 2127 Korean matches, 28 broken links, 38 horizontal rules
- **Fix**: Split long paragraphs, fix broken links, reduce horizontal rules

### 5. design/03-sequences/render-graph.md - Broken Links
- **Issues**: 14 broken links, 2 long paragraphs, 1365 Korean matches
- **Fix**: Fix broken links, split long paragraphs

### 6. design/03-sequences/rendering.md - Broken Links
- **Issues**: 29 broken links, 3 long paragraphs, 1233 Korean matches
- **Fix**: Fix broken links, split long paragraphs

### 6. roadmap/phase5.md - Long Paragraphs & Table Issues
- **Issues**: 17 long paragraphs, 11 table rows with long cells, 4255 Korean matches, 16 broken links
- **Fix**: Split long paragraphs, fix table formatting, fix broken links

## Priority 2: High Impact Documents

### design/03-sequences/passes/environment-pass.md - 16 broken links
### design/03-sequences/async-asset-loading.md - 11 broken links
### design/03-sequences/batching-instancing.md - 12 broken links
### design/03-sequences/render-graph.md - 14 broken links
### design/03-sequences/rendering.md - 29 broken links
### design/02-components/rhi.md - 9 broken links

## Priority 3: Benchmarks & Roadmap (Cleanup)

### Roadmap files - Excessive horizontal rules, long paragraphs
- roadmap/phase1.md: 166 horizontal rules
- roadmap/phase3.md: 210 horizontal rules
- roadmap/phase4.md: 23 horizontal rules
- etc.

### Benchmarks - Excessive horizontal rules, long paragraphs
- phase1/phase1-baseline.md: 68 horizontal rules
- phase1/phase1-profiler-overhead.md: 71 horizontal rules
- phase4/phase4-baseline.md: 67 horizontal rules
- phase5/phase5-c6.md: 64 horizontal rules
- etc.

## Implementation Strategy

### Phase 1: Fix Critical Structure (Week 1)
1. Fix GETTING_STARTED.md heading hierarchy
2. Fix broken links in top 10 most problematic files
2. Reduce excessive horizontal rules in top 10 files
3. Split long paragraphs in top 10 files

### Phase 2: Consistency & Navigation (Week 2)
1. Fix remaining broken links
2. Standardize heading hierarchy across all docs
3. Improve cross-references
4. Standardize terminology

### Phase 3: Content Quality (Week 3)
1. Split long paragraphs
2. Improve table formatting
3. Improve code block context
4. Add missing context to diagrams

### Phase 4: Polish & Validation (Week 3-4)
1. Validate all links
2. Check Mermaid diagrams
3. Run git diff --check
4. Final consistency review

## Key Principles for Fixes

1. **Preserve technical accuracy** - Never change technical meaning
3. **Progressive disclosure** - General to specific
4. **One idea per paragraph** - Split long paragraphs
5. **Consistent headings** - h1 -> h2 -> h3 -> h4
5. **Descriptive links** - No "here" or "click here"
6. **Consistent terminology** - Use exact source identifiers
6. **Descriptive link text** - Not "here" or "click here"
7. **Reduce horizontal rules** - Use sparingly
8. **Tables for structured data** - Not for long explanations
9. **Code blocks with context** - Explain before and after
10. **Mermaid diagrams** - Keep labels concise