---
name: Bug report
about: A save loads in the wrong place, a weapon is missing or locked, a crash on load...
title: ""
labels: bug
---

**What happened?**
<!-- E.g. "I loaded my manual save and spawned next to the house with the wake-up animation." -->

**What did you expect?**

**Steps**
1. Where and how you saved (manual save in the pause menu / autosave / after a mission):
2. Were you carrying weapons, were you in a vehicle?
3. What you did to load it (Load Game / Continue):

**Settings you changed** <!-- the line "load where saved: switched off in the ini: ..." in vise.log -->

**Versions**
- Load Where Saved: <!-- 1.2.0; also the line "load where saved 1.2.0: ready ..." in vise.log -->
- Game build: <!-- 1.0.2.1 -->
- VODKA: <!-- e.g. 0.7.4 -->
- VISE: <!-- e.g. 0.9.1 -->
- `exact_load` / `log_events` in `plugins\load-where-saved.ini`:
- Other mods / plugins installed:

**Log**
Right after the problem, close the game and attach `vise.log` (it is next to `vodka.exe`). If it is huge,
paste only the lines that contain `load where saved`:

```powershell
Select-String -Path .\vise.log -Pattern 'load where saved' | ForEach-Object Line | Set-Content lws-lines.txt
```

Attach the file instead of pasting long text. The log can contain folder paths from your PC; remove them
if you do not want to share them.
