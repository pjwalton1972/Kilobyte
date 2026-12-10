// SPDX-License-Identifier: GPL-3.0-or-later
// Kilobyte's website: the monitor that changes computer, the download for
// this visitor's system, and the current release's version number.
(function () {
    "use strict";
    var reduceMotion = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;

    // ------------------------------------------------------------ the monitor
    var screen = document.querySelector(".screen");
    var shows = JSON.parse(document.getElementById("shows").textContent);
    var img = screen.querySelector("img");
    var name = document.querySelector(".badge .name");
    var year = document.querySelector(".badge .year");
    var at = 0, timer = null;

    shows.forEach(function (s) { new Image().src = s.src; });   // ready before they're needed

    function show(i) {
        at = (i + shows.length) % shows.length;
        var s = shows[at];
        var swap = function () {
            img.src = s.src;
            img.alt = s.name + " starting up";
            name.textContent = s.name;
            year.textContent = s.year;
        };
        if (reduceMotion) { swap(); return; }
        screen.classList.remove("switching");
        void screen.offsetWidth;                // restart the animation
        screen.classList.add("switching");
        setTimeout(swap, 170);                  // change it while the picture is a line
    }
    function start() { if (!reduceMotion && !timer) timer = setInterval(function () { show(at + 1); }, 3600); }
    function stop() { clearInterval(timer); timer = null; }

    screen.addEventListener("click", function () { stop(); show(at + 1); start(); });
    screen.addEventListener("keydown", function (e) {
        if (e.key === "Enter" || e.key === " ") { e.preventDefault(); stop(); show(at + 1); start(); }
    });
    screen.addEventListener("mouseenter", stop);
    screen.addEventListener("mouseleave", start);
    document.addEventListener("visibilitychange", function () { document.hidden ? stop() : start(); });
    start();

    // ------------------------------------------------------------ the right download
    var ua = navigator.userAgent, platform = (navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform || "";
    var os = /Android/i.test(ua) ? "android"
        : /iPhone|iPad|iPod/i.test(ua) || (/Mac/i.test(platform) && navigator.maxTouchPoints > 1) ? "ios"
        : /Win/i.test(platform) ? "windows"
        : /Mac/i.test(platform) ? "macos"
        : /Linux|X11|CrOS/i.test(platform + ua) ? "linux" : "";
    var main = document.querySelector(".get .button");
    var row = os && document.querySelector('.files tr[data-os="' + os + '"]');
    if (row) {
        var link = row.querySelector("td.file a");
        main.href = link.href;
        main.querySelector("span").textContent = "Download for " + row.dataset.label;
        row.classList.add("mine");
    } else if (os === "ios") {
        document.querySelector(".get .other").textContent = "There isn't a version for iPhone and iPad yet. Kilobyte runs on Android, Windows, macOS and Linux.";
    }

    // ------------------------------------------------------------ the version
    var release = document.querySelector(".release");
    fetch("https://api.github.com/repos/pjwalton1972/Kilobyte/releases/latest")
        .then(function (r) { return r.ok ? r.json() : null; })
        .then(function (r) {
            if (!r || !r.tag_name) return;
            var d = new Date(r.published_at);
            var when = d.toLocaleDateString("en-GB", { day: "numeric", month: "long", year: "numeric" });
            release.textContent = "Version " + r.tag_name.replace(/^v/, "") + ", released " + when + ".";
            var v = document.querySelector(".get .version");
            if (v) v.textContent = "Version " + r.tag_name.replace(/^v/, "") + ". ";
        })
        .catch(function () {});
})();
