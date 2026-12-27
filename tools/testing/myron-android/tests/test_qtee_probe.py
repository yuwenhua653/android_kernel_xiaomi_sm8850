#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run both SMCInvoke probes and optionally check the merged Myron DTBs."""
from pathlib import Path
import sys

from check_boards import nodes, strings
from check_hardware import cells
from run import check, definitions

kernel = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
driver = kernel / "drivers/firmware/qcom/smcinvoke"
check("qtee_probe", driver / "smci.c", ["smcinvoke_probe"],
      types=definitions(driver / "si_core.c", ["si_core_ready", "si_core_probe"]))

for file in sys.argv[2:]:
    tree = nodes(Path(file).read_bytes())
    active = {k: v for k, v in tree.items() if v.get("status", b"okay\0") in (b"okay\0", b"ok\0")}
    assert strings(tree["/"]["compatible"]) in (["qcom,canoe"], ["qcom,canoep"])
    for names in ({"qcom,scm"}, {"qcom,mem-object", "qcom,si-core"}, {"qcom,smcinvoke"},
                  {"qcom,tee-shared-memory-bridge"}, {"qcom,dma-heaps"}, {"xiaomi,xiaomi-fp"}):
        matches = [k for k, v in active.items() if names.intersection(strings(v.get("compatible", b"")))]
        assert len(matches) == 1, (file, names, matches)
    pools = set()
    for name in ("qcom,qseecom", "qcom,qseecom-ta"):
        heap, = [v for v in active.values() if strings(v.get("qcom,dma-heap-name", b"")) == [name]]
        assert cells(heap["qcom,dma-heap-type"]) == (2,)
        pool, = [v for v in active.values() if v.get("phandle") == heap["memory-region"]]
        assert "shared-dma-pool" in strings(pool["compatible"])
        assert "reusable" in pool and "no-map" not in pool
        pools.add(heap["memory-region"])
    assert len(pools) == 2
if sys.argv[2:]:
    print(f"PASS single SMCInvoke transport, SHM bridge and QSEE pools on {len(sys.argv) - 2} boards")
