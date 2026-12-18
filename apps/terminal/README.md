# Terminal

Open Terminal on the device and type `help`, `help keys` or `help syntax`. The app reads the microSD card. It keeps command history in memory while it is open. It runs built-in commands only. It cannot change files, launch binaries or connect to a remote host.

Use Tab for completion, Fn with Up or Down for history, and Shift with Fn and Up or Down to scroll. Ctrl+C cancels the command. Esc closes the app.

Try a pipeline on a text file on the card.

```sh
pwd
ls -la
cat "notes/today.txt" | grep -in train | head -n 5
echo "one two three" | wc -w
```

Up to four commands can run in a pipeline. The filters are `grep`, `head` and `wc`. The search text for `grep` is literal. Use quotes or a backslash for spaces in a path.

The 19 commands are `basename`, `cat`, `cd`, `clear`, `date`, `df`, `dirname`, `echo`, `false`, `grep`, `head`, `help`, `history`, `ls`, `pwd`, `tail`, `true`, `uname` and `wc`.
