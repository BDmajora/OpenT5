// A map from an integer key (an entity address, a convex hull key, a gjk character-controller id) to an opaque pointer,
// stored in a phys_inplace_avl_tree. The tree links the nodes in place, so the map only has to own the nodes:
//   generic_avl_map_add      allocates a node for (key -> data), links it and returns it,
//   generic_avl_map_destroy  unlinks the node for `key`, frees it and returns the data it held (null when absent).
// Callers keep the data's lifetime to themselves (the mover, convex hull and gjkcc databases free it after the call).
#include "phys_collision.h"
#include "phys_gjk.h"

static phys_simple_allocator<generic_avl_map_node_t> g_generic_avl_map_node_allocator;

generic_avl_map_node_t *__cdecl generic_avl_map_add(
    phys_inplace_avl_tree<uintptr_t, generic_avl_map_node_t, generic_avl_map_node_t> *gam,
    void *data,
    uintptr_t avl_key)
{
    iassert(gam);
    iassert(!gam->find(avl_key));

    generic_avl_map_node_t *node = g_generic_avl_map_node_allocator.allocate();
    node->m_data = data;
    gam->add(avl_key, node); // stores the key in the node through the tree's accessor
    iassert(node->m_avl_key == avl_key);
    return node;
}

void *__cdecl generic_avl_map_destroy(
    phys_inplace_avl_tree<uintptr_t, generic_avl_map_node_t, generic_avl_map_node_t> *gam,
    uintptr_t avl_key)
{
    iassert(gam);

    generic_avl_map_node_t *node = gam->find(avl_key);
    if (!node)
        return nullptr;

    void *data = node->m_data;
    gam->remove(avl_key);
    g_generic_avl_map_node_allocator.free(node);
    return data;
}
