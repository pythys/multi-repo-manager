# mrm

mrm keeps the Git repositories on disk in line with a config file that lists
them.

## Language

**Workspace**:
The directory that holds a config file and the trees it lists. Never used of a
single tree.
_Avoid_: Project, manager repo

**Tree**:
A set of repos that share one root directory.
_Avoid_: Workspace, group

**Root**:
The directory that a tree's repo names are relative to.
_Avoid_: Base path, find path

**Declared repo**:
A repo listed in the config, in any tree. It is the directory its path leads to,
however that path is spelled.
_Avoid_: Tracked repo, configured repo, known repo

**Undeclared repo**:
A repo found on disk under a root but not listed in the config.
_Avoid_: Untracked repo, extra repo

**Tracked branch**:
A local branch that has an upstream. Never used of repos.
_Avoid_: Configured branch
