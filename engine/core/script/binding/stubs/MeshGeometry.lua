---@meta _
-- Hand-written shape of Mesh:setGeometry's argument (engine/core/script/binding/GameObjectClassesLua.cpp,
-- MeshSystem::createMesh), appended to the generated stubs.

---A mesh's geometry from per-vertex arrays (Unity's Mesh.vertices, normals, uv, colors, triangles). Each
---array is a list of vectors or a flat list of numbers (3, 3, 2 and 4 a vertex)
---@class MeshGeometry
---@field positions (Vector3|number)[] # the vertices, local space
---@field normals? (Vector3|number)[] # one a vertex (default: smooth, from the triangles)
---@field uvs? (Vector2|number)[] # one a vertex, texture coordinates (default 0, 0)
---@field colors? (Vector4|number)[] # one a vertex, linear RGBA tinting as a model's vertex colours (default white)
---@field indices? integer[] # 0-based, three a triangle, counter-clockwise from the front (default: the vertices in order)
---@field dynamic? boolean # rebuilt often: the GPU buffers are rewritten in place while the counts stay (default false)
---@field reserve? MeshGeometryReserve # with dynamic: room kept for a geometry that grows and shrinks

---Room a dynamic mesh keeps (Mesh:setGeometry's reserve): while a later call with a reserve fits it, the GPU
---buffers are rewritten in place and only the filled part is sent; past it they grow to 1.5 times the room, or more
---@class MeshGeometryReserve
---@field vertices? integer # vertices (default: as many as given)
---@field indices? integer # indices, three a triangle (default: as many as given)
