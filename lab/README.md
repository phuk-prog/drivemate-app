# The lab: 114 targets, in categories

`plan.tsv` has the categories in the order they are done, the quickest and easiest to change first, with how hard each test is.
`targets.tsv` has each target, its limit and its category. Every target is in one category; the 8 in category 0 cannot be proved without
real journeys, a running service or a list of known faults.

## For each category
1. Say how long the first run will take, then start it.
2. Run it. The result of each target is pass, fail or "no fault seen". Of two limits, the stricter of ours and the official one counts.
3. Fix what fails, on a branch of its own. `main` stays as it is until the owner says so.
4. Run again only what the fix can have changed. If a fix changes what an earlier category measured, that one is run again too.
5. Write down before and after for each target, and go on to the next.

Categories 1 to 9 are the 114 targets and nothing else. Whatever else is wrong or could be better goes into `findings.tsv` and waits for category 10,
with the further checks in `extra.tsv`. Only what is unsafe or against the law is told at once. Category 11, the one short drive with everything
together, comes last.

## How much is enough
A share is only proved by enough tries: with no fault at all, about 3 divided by the share allowed to go wrong (19 times in 20).
So 95 in 100 takes 60, 99 takes 300, 99.9 takes 3,000, 99.99 takes 30,000, and one false reroute in 1,000 miles takes 3,000 miles.
Where that many cannot be had (crash-free journeys, with the real app), the result says "no fault seen in N", never "pass".
A time is the slowest but for 5 in 100. All of it is for a Google Pixel 11 (`pixel11.json`). Times on a
computer are 2.5 times over: the phone's slowest cores, or the phone when it is hot, by published benchmarks and a margin. On an emulator with
the Pixel 11's screen, 120 Hz and Android, times say "emulator": its graphics are drawn by a processor and not by the phone's Tensor G6 chip, so frame
rates there are far lower than on the phone.

## Starting
Categories 1 to 6 run on a computer, with the app's own engine. 7 to 9 and 11 need an emulator: put the number in `go.txt` and push, and GitHub
runs just that (`.github/workflows/lab.yml`). Any other push starts nothing. All four use one build, which is kept while the app stays the same.
