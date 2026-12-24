# Pomodoro (example plugin)

A focus timer for µShellNT's bars, written as a third-party plugin would be:
it uses only the public, stable API ([docs/plugin-api.md](../../docs/plugin-api.md))
and asks for no permission. [docs/tutorial-first-widget.md](../../docs/tutorial-first-widget.md)
builds it step by step.

| File | What it is |
|---|---|
| `plugin.json` | the manifest: a widget, one Control Center card, three settings |
| `Widget.qml` | on the bar: the minutes left and a ring; a click starts or stops |
| `Card.qml` | in the Control Center: the round, the time left, Start / Stop |

Try it in a running shell, reloaded on every save:

```
ushellnt dev examples/example.pomodoro
```

Check it the way the plugin index would:

```
python3 tools/check-plugin.py --strict examples/example.pomodoro
```

CC0-1.0: copy it, change it, keep what you make.
