CREATE TABLE IF NOT EXISTS reports (
  id INTEGER PRIMARY KEY,
  kind TEXT NOT NULL,
  road TEXT NOT NULL,
  lat REAL NOT NULL,
  lon REAL NOT NULL,
  heading INTEGER,
  cell TEXT NOT NULL,
  seen INTEGER NOT NULL,
  until INTEGER NOT NULL,
  mark TEXT NOT NULL
);
CREATE INDEX IF NOT EXISTS reports_cell ON reports (cell, until);
CREATE INDEX IF NOT EXISTS reports_mark ON reports (mark, seen);
