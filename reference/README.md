# Reference files

These files belong to FNIRSI and Atlan4, so the repo links to them instead of carrying copies.

| File | Source | SHA-256 |
| --- | --- | --- |
| `DSO152_APP_V0.1.bin`, the stock FNIRSI application | FNIRSI's [manuals and firmware page](https://www.fnirsi.com/pages/manuals-firmwares?category=digital-oscilloscope) | `4b79cb402d3e453f01f1b2a72a08349c770d2bf777c0899bc09b0fea26b2631e` |
| `DSO152_schematics_en.pdf`, the redrawn schematic | [Atlan4/DSO152-custom-firmware](https://github.com/Atlan4/DSO152-custom-firmware/blob/main/DSO152_schematics_en.pdf) | `6924e70a151291a6da79585162e2e0294d60ed13dcf28930444790278a2270df` |
| DSO-152 user manual | FNIRSI's [manuals and firmware page](https://www.fnirsi.com/pages/manuals-firmwares?category=digital-oscilloscope), or [ManualsLib](https://www.manualslib.com/manual/3953804/Fnirsi-Dso152-S.html) | |

Check a downloaded stock image against its hash before flashing it.

```bash
sha256sum DSO152_APP_V0.1.bin
```
