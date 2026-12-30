# Use sequential IDs with reserved zero for empty string

Status: accepted (generated, pending human review)

## Context

The specification requires a 32-bit `Symbol` where `Symbol{}` is the empty string, and two kinds of interners: one with sequential IDs and one with stable IDs. The 64-bit `stable_id` hash cannot fit into `Symbol`, so the stable registry uses a 32-bit hash.

## Decision

Reserve `Symbol` ID 0 for the empty string. `Interner` assigns sequential IDs starting at 1. `StableRegistry` uses the 32-bit FNV-1a hash (`stable_id32`) as the ID, remapping 0 to 1 to avoid conflict with empty. `stable_id` remains a separate 64-bit function for external use.

## Consequences

IDs are compact and `Symbol{}` semantics are clear. `StableRegistry` may theoretically collide, but this is detected and reported as `HashCollision`. Serialization excludes the empty string, reducing file size.
