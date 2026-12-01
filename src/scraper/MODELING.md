---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-10-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Scraper Evaluation Model

**Purpose and audience:** Describes the scoring contract implemented by scraper maintainers and integrators. This is a document-quality/relevance filter, not a trained classifier or a legal-validity assessment.

## Inputs and outputs

`IScraperLLMEvaluator::evaluate(text, url, gap, threshold)` receives extracted
page text and a `GapContext` containing an ID, description, and keyword list.
The result carries `quality_score`, `gap_relevance`, summary, key entities,
discard state, evaluation-failure state, and fallback/degradation fields.
Production orchestration independently requires both scores to be finite
values in `[0, 1]`.

## LLM path

When compiled with `THEMIS_ENABLE_LLM`, a default LLM plugin is available, and text is non-empty, the evaluator sends a German-language prompt containing the gap fields and a text prefix capped at 3,000 characters. It requests JSON with `quality_score`, `gap_relevance`, `summary`, `key_entities`, and `discard_reason`, at temperature 0.1 and a 256-token limit.

The parser extracts the outermost JSON object. Missing numeric score fields,
malformed JSON, and non-finite/out-of-range values mark `evaluation_failed`
and cannot be written. Exceptions during inference before a response use the
heuristic path as an explicitly labeled degraded result. The model path is
therefore sensitive to model availability, model behavior, truncation, and
schema omissions.

## Heuristic fallback

The fallback lowercases text and each configured keyword, then counts every non-overlapping substring occurrence. Its current scoring is:

```text
density       = hits / (keyword_count * (text_length / 1000 + 1))
gap_relevance = min(1, density * 3)
length_score  = min(1, text_length / 2000)
quality_score = 0.4 * length_score + 0.6 * gap_relevance
```

With no keywords, relevance is zero and quality is only the length contribution. Empty text is discarded. These are deterministic formula outputs for fixed input bytes and threshold, but they are coarse proxies: substring matches are not semantic matches, and text length is not a measure of correctness.

## Decision semantics and evaluation

The configured `quality_threshold` sets `below_threshold`; a non-empty
`discard_reason` or `evaluation_failed` also causes discard. Missing/malformed
score fields and out-of-range/non-finite values cannot be written. The
pipeline does not require `gap_relevance` to exceed a separate threshold.
Heuristic output is marked `used_fallback` with a reason; production
integrations must treat it as degraded and inspect both scores before
high-consequence use.

Regression tests should pin identical text, keywords, and threshold, then assert score components, boundary behavior at the threshold, malformed model output, and inference failure fallback. Track acceptance/discard counts from `ScraperRunStats`; those counters describe pipeline decisions, not model accuracy. See [RESEARCH.md](./RESEARCH.md), [API.md](./API.md), and [`scraper_llm_evaluator.cpp`](./scraper_llm_evaluator.cpp).

**AI-assisted documentation:** Exact model backend not verifiable from final document text alone.
