"""Exhaustively check finite chain shapes and single-head transitions."""
from itertools import product


def region(root, links):
    seen = set()
    while root is not None:
        if root in seen or root not in links:
            raise ValueError("cycle or missing node")
        seen.add(root)
        root = links[root]
    return seen


def valid(roots, links):
    covered = set()
    try:
        for root in roots:
            chain = region(root, links)
            if chain & covered:
                return False
            covered.update(chain)
    except ValueError:
        return False
    return covered == links.keys()


assert valid([None], {})
assert not valid([0], {0: 0})
assert not valid([0, 1], {0: 2, 1: 2, 2: None})
states = set()
for n in range(5):
    choices = [None, *range(n)]
    for root, *edges in product(choices, repeat=n + 1):
        links = dict(enumerate(edges))
        if not valid([root], links):
            continue
        states.add(bool(links))
        links[n] = root
        assert valid([n], links)
        head = n
        while head is not None:
            head = links.pop(head)
            assert valid([head], links)
        assert not links
assert states == {False, True}


def removable(roots, links, loans, detached):
    """Check a concrete forest of chains with cross loans before removal."""
    if not valid(roots, links):
        return False
    if any(a not in links or b not in links for a, b in loans):
        return False
    if detached not in links:
        return False
    retired = region(detached, links)
    return all(a in retired or b not in retired for a, b in loans)


assert removable([0, 1], {0: None, 1: None}, [], 1)
assert not removable([0], {0: 1, 1: 0}, [], 0)
assert not removable([0, 1], {0: None, 1: None}, [(0, 1)], 1)
assert not removable([0, 1], {0: None, 1: None}, [(0, 1), (1, 0)], 0)
assert not removable([0, 1], {0: None, 1: 2, 2: None}, [(0, 2)], 1)
