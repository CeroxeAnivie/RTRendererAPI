#ifndef RTR_LIGHTING_BUDGET_POLICY_H
#define RTR_LIGHTING_BUDGET_POLICY_H

// Deterministic work units, not measured ray times. Coverage and receiver
// ownership are outside the optional ceiling and stay bounded by their own
// finite work loops. Unused shares are deliberately not reallocated: doing so
// would require another scene pass / synchronization in the normal pipeline.
#define RTR_OPTIONAL_LIGHTING_DIVISOR 5u
#define RTR_OPTIONAL_SUN_SHARE_DIVISOR 4u
#define RTR_OPTIONAL_SUN_EXTRA_PER_LINK 3u
#define RTR_OPTIONAL_DIRECT_SITE_COST 4u
#endif
