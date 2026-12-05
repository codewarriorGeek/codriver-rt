| Configuration | Alerts | p50 | p90 | p99 | p99.9 | max | within 1 ms | within 100 ms |
|---|---|---|---|---|---|---|---|---|
| idle | 2999 of 2999 | 104 us | 246 us | 427 us | 1751 us | 3331 us | 99.60 % | 100.00 % |
| LLM busy | 3000 of 3000 | 198 us | 317 us | 389 us | 729 us | 5574 us | 99.90 % | 100.00 % |
| LLM + CPU hogs | 3000 of 3000 | 64 us | 86 us | 188 us | 303 us | 319 us | 100.00 % | 100.00 % |
| naive: one priority | 2970 of 2970 | 19005 us | 22983 us | 27923 us | 31011 us | 32012 us | 0.00 % | 100.00 % |
