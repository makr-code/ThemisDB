# Vector scalar index encoding fix

## Affected files

- `include/storage/base_entity.h`
- `src/storage/base_entity.cpp`
- `src/server/vector_api_handler.cpp`
- Focused BaseEntity and vector HTTP tests
- Module-local `src/rag` and `src/server` README/architecture/API/roadmap docs, only where their existing claims change

## Plan

1. Add one documented BaseEntity scalar-index encoder for string, integer, double, and boolean values.
2. Use it for both entity field extraction and JSON `/vector/search` filter construction.
3. Add focused encoding assertions and an indexed numeric-equality HTTP search regression test.
4. Build the smallest affected test targets and run their focused CTests.

## Acceptance

- A typed JSON scalar produces the same text as the corresponding stored BaseEntity scalar.
- Indexed `/vector/search` equality works for numeric, boolean, and string values.
- Existing absent/empty-filter, validation, and failure behavior remains intact.
