# Review

Failure means a collective returning incorrect output, hanging, or interfering with a serving GPU. Treat this as important.
Review the changed behavior and identify repeated instances. Cite `file:line` and a
concrete failure path for every finding. Skip checks already covered by CI and
unrelated generated changes. Limit style or naming nits to five. One fresh review
round; resolve findings or close with reasons. This is advisory, not a release gate.
