\connect analyze_db

CREATE TABLE IF NOT EXISTS reports (
    id            BIGSERIAL PRIMARY KEY,
    submission_id BIGINT      NOT NULL,
    student       TEXT        NOT NULL,
    assignment_id TEXT        NOT NULL,
    success       BOOLEAN     NOT NULL,
    status        TEXT        NOT NULL,
    checks        JSONB       NOT NULL,
    files_total   INTEGER     NOT NULL DEFAULT 0,
    cpp_files     INTEGER     NOT NULL DEFAULT 0,
    main_file     TEXT        NOT NULL DEFAULT '',
    version       INTEGER     NOT NULL DEFAULT 1,
    analyzed_at   TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (student, assignment_id)
);

CREATE INDEX IF NOT EXISTS idx_reports_assignment ON reports (assignment_id);
