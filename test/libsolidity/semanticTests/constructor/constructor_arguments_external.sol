contract Main {
    bytes3 name;
    bool flag;

    constructor(bytes3 x, bool f) {
        name = x;
        flag = f;
    }

    function getName() public returns (bytes3 ret) {
        return name;
    }

    function getFlag() public returns (bool ret) {
        return flag;
    }
}
// ====
// bytecodeFormat: legacy
// ----
// constructor(): "abc", true
// gas irOptimized: 80038
// gas irOptimized code: 23800
// gas legacy: 85098
// gas legacy code: 58200
// gas legacyOptimized: 80048
// gas legacyOptimized code: 22400
// gas ssaCFGOptimized: 79926
// gas ssaCFGOptimized code: 22200
// getFlag() -> true
// getName() -> "abc"
