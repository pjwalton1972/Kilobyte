RetroBeeb Server 0.4.3

- MDFS: copying many files (with Multicopy, say) could hang, and the MDFS then answered nobody until the server was restarted. Its network chip was waiting behind its timer and disc interrupts, so messages were cut short or missed while the disc was busy. The network now comes first, as on SJ's own hardware.
- A station's call sent twice was sometimes passed on as if it were data, which could stop a file being read or put two stray bytes in it. The same is fixed in RetroBeeb 0.4.53's own Econet link.
- If the server is restarted, stations need to *I AM again once the MDFS has started, which takes about half a minute.

RetroBeeb Server 0.4.2

- MDFS: "Remove the hard disc" on the MDFS page takes the SCSI hard disc out and restarts the MDFS without it. The disc's image is kept in the server's data folder as mdfs/hd.img.old.

RetroBeeb Server 0.4.1

- BeebEm and other machines over AUN: large files and long catalogues could hang. The server took a packet as delivered once it was sent; now it sends it until the other end acknowledges it. A packet that comes twice because an acknowledgement was lost is no longer delivered twice.
- MDFS: its key. "Turn to SYST" on the MDFS page turns the front panel's key while the server is running, so a user with system privilege can edit the password file (which says "Key locked" at RUN) and set the clock. Turn it back to RUN afterwards; restarting the MDFS does too.

RetroBeeb Server 0.4.0

- Windows and Mac versions. On both, the server is a tray (Windows) or menu bar (Mac) app: its menu opens the admin page or stops the server, and the admin page opens by itself the first time. Everything works as on Linux, apart from the Pi Econet Bridge HAT (a Pi's alone): a Mac or PC joins the network over AUN. Its settings and discs are kept in AppData\Roaming\RetroBeeb Server (Windows) or ~/Library/Application Support/RetroBeeb Server (Mac).
- Windows: unzip RetroBeeb-Server-Windows-x64.zip anywhere and run RetroBeeb Server.exe; allow it through the firewall when Windows asks, so Econet stations can reach it.
- Mac: unzip RetroBeeb-Server-macOS.zip, move RetroBeeb Server to Applications, and open it with right-click > Open the first time. Allow it on the local network when macOS asks.

RetroBeeb Server 0.3.0

- The server now comes with what its file servers need: the BBC's ROMs, Acorn's Level 3 software, SJ Research's MDFS boot ROM and Amcom's WFS ROM. "Set up all the file servers" on the Overview page (or "Use the files that came with the server" on each server's page) puts them in place and switches the servers on; files of your own are kept. MDFS still needs its system floppy, and E-Net its Winchester (made on the E-Net page).

RetroBeeb Server 0.2.10

- E-Net's printer: what the server BBC prints goes to enet/printer.txt, with a "Download the printout" button on the E-Net page (and the same for the MDFS's printer port). Printing from a station isn't working yet.

RetroBeeb Server 0.2.9

- E-Net starts with *ASKON, so a station's *ASK message appears in the server's log (as `Sttn 01: HELLO`). With *ASKOFF, *ASK leaves the station waiting.

RetroBeeb Server 0.2.8

- E-Net: logging on took three goes when the client listed more than one of this server's stations (as it does with Level 3, MDFS and E-Net all set up). The client sends E-Net frames to every station it knows, and the server passed each copy to E-Net, so every request arrived three times. It now takes E-Net frames only on E-Net's own port.

RetroBeeb Server 0.2.7

- E-Net Users: new users start at priority 40, with a hint on the levels schools used (*IAM needs C0 or more).

RetroBeeb Server 0.2.6

- E-Net Users: the E-Net page lists the Winchester's users and adds, changes and removes them. A new user gets a home area of their own (&20K by default), made by WFS itself on the server's console with the manager's password, and owned by them; they log on with *NET, their number and password, and land there. Removing a user keeps their home area and files.

RetroBeeb Server 0.2.5

- E-Net: a new Winchester gets a proper root catalogue (its header at sector &4020, owned by user 0000), so *CAT shows the disc's length and *DEFSUB works from the start.
- E-Net: an ESCAPE button beside the server's keyboard. The server starts in *REPORT, which takes no commands, and ESCAPE (which couldn't be typed before) leaves it.

RetroBeeb Server 0.2.4

- A new E-Net Winchester gives the manager (user 00) priority FF, as *WHO should show. It was 00, so the manager couldn't set file priorities with *ACCESS. A Winchester made with an earlier version can be fixed by making a new one (or ask for a fix-up for an existing one).

RetroBeeb Server 0.2.3

- Adding files updates a waiting server straight away: its "Missing" list used to stay as it was when it last tried to start (so files that had arrived still showed as missing until Restart), and it now starts by itself once it has everything.
- The E-Net page has its own button for adding the BBC's ROMs (the same ones Level 3 uses), and says which it needs.

RetroBeeb Server 0.2.2

- MDFS utility mode now reaches SJ's utility program (format, initialise, list and verify discs, station number...). It used to stop at SJ's monitor, because the box was sent RETURN before its ROM had finished starting. So making a new hard disc and formatting it from the page works now.
- The MDFS 1.05 boot ROM works as well as 1.03.

RetroBeeb Server 0.2.0

- SJ Research's MDFS file server: the MDFS box emulated as hardware, running SJ's software from its system floppy (your MDFS 1.03 boot ROM and system floppy), with its serial terminal (SJ's monitor and utility program) on the web page, its station number set from the page, and a SCSI hard disc made from the page.
- Amcom's E-Net file server: a BBC running Amcom's WFS with its Winchester, its *REPORT console on the web page, and a new Winchester made from the page. Over AUN it reaches Kilobyte and RetroBeeb with Amcom's E-Net client, which carry its frames whole.
- Level 3, MDFS, E-Net and the built-in file server run together, each on its own station (254, 252, 251 and 250 to start with).

Packages: amd64 (PCs and VMs), arm64 (64-bit Raspberry Pi OS), armhf (32-bit Raspberry Pi OS).
