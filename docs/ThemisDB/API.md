# ThemisDB API

# ThemisDB API

The root API composition documents the transport-visible administrative
capability `vector_index_inventory`. It is an MCP tool owned by the `index`
module, admitted through the existing MCP `admin` network gate and separately
authorized by the `vector:index:inventory` credential scope. Its only provider
is the host-owned `ScopedVectorWriterRegistry`; responses contain exact tenant,
collection, logical index and manager metadata plus source generation and
truthful complete/partial/failed state. Pagination uses one opaque,
operation-owned cursor. The tenant-scoped `vector_index_list` contract is
unchanged.

Canonical details: [index API](../../src/index/API.md) and
[MCP API specification](../de/apis/MCP_API_SPECIFICATION.md).
