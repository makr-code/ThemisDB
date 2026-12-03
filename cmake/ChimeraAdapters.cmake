# CHIMERA benchmark/test adapter sources.
# This list is consumed only by opt-in focused tests; never append it to product targets.

set(THEMIS_CHIMERA_SOURCES
    # Chimera Adapter Factory and Reference Implementation
    ../external/chimera/src/chimera/adapter_factory.cpp
    ../src/chimera/themisdb_adapter.cpp
    # Relational / document adapters
    ../external/chimera/src/chimera/mongodb_adapter.cpp
    ../external/chimera/src/chimera/postgresql_adapter.cpp
    # Full-text / vector search adapters
    ../external/chimera/src/chimera/elasticsearch_adapter.cpp
    ../external/chimera/src/chimera/pinecone_adapter.cpp
    ../external/chimera/src/chimera/qdrant_adapter.cpp
    ../external/chimera/src/chimera/weaviate_adapter.cpp
    # Graph database adapter
    ../external/chimera/src/chimera/neo4j_adapter.cpp
)
