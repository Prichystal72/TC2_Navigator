# TC2 Navigator – demo

A helper for TwinCAT 2 PLC Control: it shows the unit you are working on in the project tree and opens the global search with one shortcut. The screenshots come from a sample project.

## Select the open unit in the tree

`FB_Gripper` is open, but the tree is collapsed:

![Before](img/1-before.png)

After `Ctrl+Shift+A` (or by itself in auto mode) the path is expanded and the unit is selected:

![After](img/2-after.png)

## Global search

`Ctrl+Shift+F` opens the search for the whole project, with no object selection:

![Search](img/3-search.png)

The *Meldungsfenster* (message window) button lists the hits:

![Results](img/4-results.png)

Double-click a hit: the unit opens and the navigator selects it in the tree:

![Jump](img/5-jump.png)

## Find in the project tree

`Ctrl+Shift+S`, type a part of the name; Enter selects it in the tree, Ctrl+Enter also opens it.

![Find in tree](img/8-find.png)

## SFC jump

Select a step or transition in the chart and press `Ctrl+Shift+W` to open its code. Press it again to return to the box in the chart.

![Step code](img/10-sfc-code.png)

![Back in the chart](img/11-sfc-back.png)

## Your own shortcuts

Right-click the tray icon → *Settings...*

![Settings](img/6-settings.png)

## Version and build

Right-click the tray icon → *About...*

![About](img/7-about.png)
