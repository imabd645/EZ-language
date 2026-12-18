# EZ Math API

The `math` package provides numeric utilities, statistics, probability
distributions, numerical methods, geometry, linear algebra, complex numbers,
and polynomial operations. Import it with:

```ez
use "math"

out sin(PI / 2)                         # 1
out Statistics([2, 4, 4, 6]).mean()    # 4
out normalCDF(0)                        # approximately 0.5
```

The package has no external dependencies. Its public functions and models are
available in the importing scope.

## Constants

| Name | Meaning |
|---|---|
| `PI` | π |
| `TAU` | 2π |
| `E` | Euler's number |
| `PHI` | Golden ratio |
| `SQRT2` | Square root of 2 |
| `LN2`, `LN10` | Natural logarithms of 2 and 10 |
| `EPSILON` | Default absolute tolerance for `nearlyEqual` |

## Numeric utilities

### Conversion and scalar helpers

| Function | Description |
|---|---|
| `degToRad(degrees)`, `radToDeg(radians)` | Convert degrees and radians |
| `degToGrad(degrees)`, `gradToDeg(grads)` | Convert degrees and gradians |
| `radToGrad(radians)`, `gradToRad(grads)` | Convert radians and gradians |
| `round(value)` | Round to the nearest integer; halves round away from zero |
| `trunc(value)` | Truncate toward zero |
| `sign(value)` | Return `-1`, `0`, or `1` |
| `frac(value)` | Return the signed fractional part (`value - trunc(value)`) |
| `clamp(value, minValue, maxValue)` | Clamp a value to an inclusive interval |
| `nearlyEqual(a, b, epsilon = EPSILON)` | Compare with an absolute tolerance |
| `isNaN(value)` | Test for NaN |
| `isFinite(value)` | Return whether a numeric value is finite; non-numbers return `false` |

### Array aggregates and ranges

| Function | Description |
|---|---|
| `sum(items)` | Sum an array; an empty array returns `0` |
| `product(items)` | Multiply an array; an empty array returns `1` |
| `min(items)` / `max(items)` | Minimum or maximum of an array |
| `min(a, b)` / `max(a, b)` | Pairwise minimum or maximum |
| `minMax(items)` | Return `{ "min": ..., "max": ... }` |
| `average(items)` | Arithmetic mean |
| `range(items)` | Difference between the maximum and minimum array values |
| `range(stop)` | Sequence from `0` up to, but excluding, `stop` |
| `range(start, stop, step = 1)` | Half-open integer sequence; negative steps are supported |

Array-based `min`, `max`, `minMax`, `average`, and `range` require non-empty
arrays. Sequence bounds and steps must be integers, and the step cannot be
zero.

## Trigonometry and logarithms

The primary trigonometric functions use radians.

| Function | Description |
|---|---|
| `sin(x)`, `cos(x)`, `tan(x)` | Trigonometric functions |
| `asin(x)`, `acos(x)`, `atan(x)`, `atan2(y, x)` | Inverse trigonometric functions |
| `sinh(x)`, `cosh(x)`, `tanh(x)` | Hyperbolic functions |
| `wrapAngle(angle)` | Normalize an angle to `[-PI, PI]` |
| `sind(degrees)`, `cosd(degrees)`, `tand(degrees)` | Degree-based trigonometric functions |
| `asind(x)`, `acosd(x)`, `atand(x)`, `atan2d(y, x)` | Degree-based inverse functions |
| `ln(x)`, `log2(x)`, `log10(x)` | Natural, base-2, and base-10 logarithms |
| `log(base, x)` | Logarithm of `x` in the specified base |
| `exp(x)` | Exponential function |

Domain errors are raised for undefined operations, including `atan2(0, 0)`,
logarithms of non-positive values, invalid logarithm bases, and inverse
trigonometric inputs outside `[-1, 1]`.

## Number theory

| Function | Description |
|---|---|
| `factorial(n)` | Factorial of a non-negative integer |
| `gcd(a, b)`, `lcm(a, b)` | Greatest common divisor and least common multiple |
| `isPrime(n)` | Test primality; invalid or non-integer values return `false` |
| `nextPrime(n)` | Return the next prime greater than `n` |
| `factors(n)` | Return prime factors with multiplicity |
| `fibonacci(n)` | Return the Fibonacci number at index `n` |
| `isEven(n)`, `isOdd(n)` | Test integer parity |
| `isPowerOf2(n)` | Test whether a positive integer is a power of two |

`factorial` supports values through 20; `fibonacci` supports indices through 92.
Integer algorithms validate their inputs and report overflow rather than
returning wrapped results.

## Statistics

```ez
stats = Statistics([2, 4, 4, 4, 5, 5, 7, 9])
out stats.mean()                 # 5
out stats.median()               # 4.5
out stats.stddev()               # 2
out stats.percentile(75)         # 5.5
```

`Statistics(data)` copies the input array. Its methods are:

| Method | Description |
|---|---|
| `count()` | Number of observations |
| `sum()`, `mean()` | Sum and arithmetic mean |
| `min()`, `max()`, `range()` | Extrema and max-minus-min |
| `median()`, `mode()` | Median and most frequent value |
| `variance()`, `stddev()` | Population variance and standard deviation |
| `sampleVariance()`, `sampleStddev()` | Sample variance and standard deviation |
| `sem()` | Standard error of the mean |
| `covariance(peer)`, `sampleCovariance(peer)` | Population/sample covariance with another `Statistics` object |
| `correlation(peer)` | Correlation with another `Statistics` object |
| `weightedMean(weights)` | Weighted arithmetic mean |
| `weightedVariance(weights)`, `weightedStddev(weights)` | Weighted population variance and standard deviation |
| `percentile(percent, method = "linear")` | Percentile from 0 to 100 |
| `medianAbsoluteDeviation()` | Median absolute deviation |
| `quartiles(method = "linear")` | `{ "q1": ..., "q2": ..., "q3": ..., "iqr": ... }` |
| `summary()` | Count, sum, mean, median, mode, extrema, range, variance, and standard deviation |

Population denominators are used by `variance`, `stddev`, `covariance`, and
`correlation`; sample methods use `n - 1`. Percentile methods are `"linear"`
(default), `"nearestRank"`, `"lower"`, `"higher"`, and `"midpoint"`.
Weighted-statistics methods require matching data and weight lengths,
non-negative weights, and a positive total weight. `mode()` returns `nil` for
empty data; other undefined measurements raise an exception.

`OnlineStatistics()` accumulates data without retaining observations:

| Method | Description |
|---|---|
| `add(value)` | Add an observation; returns the accumulator |
| `merge(peer)` | Merge another accumulator; returns the receiver |
| `count()`, `mean()` | Observation count and mean |
| `variance()`, `stddev()` | Population variance and standard deviation |
| `sampleVariance()`, `sampleStddev()` | Sample variance and standard deviation |
| `summary()` | Count, sum, mean, extrema, variance, and standard deviation |

The convenience constructor `stats(data)` is equivalent to
`Statistics(data)`.

## Random numbers and sampling

| Function | Description |
|---|---|
| `seedRand(seed)` | Set the deterministic pseudo-random generator seed |
| `randInt(minValue, maxValue)` | Inclusive integer range |
| `randFloat(minValue, maxValue)` | Floating-point value between bounds |
| `randBool()` | Random boolean |
| `randChoice(items)` | Choose one element from a non-empty array |
| `randNormal(mean, stddev)` | Sample a normal distribution |
| `sampleUniform(minBound = 0, maxBound = 1)` | Sample a uniform distribution |
| `sampleExponential(rate)` | Sample an exponential distribution |
| `sampleBernoulli(probability)` | Sample a Bernoulli outcome as a boolean |

The generator is deterministic and intended for simulations, games, and tests;
it is **not cryptographically secure**.

## Probability distributions

| Function | Description |
|---|---|
| `normalPDF(x, mean = 0, stddev = 1)` / `normalCDF(x, mean = 0, stddev = 1)` | Normal density and cumulative probability |
| `uniformPDF(x, minBound, maxBound)` / `uniformCDF(x, minBound, maxBound)` | Uniform density and cumulative probability |
| `exponentialPDF(x, rate)` / `exponentialCDF(x, rate)` | Exponential density and cumulative probability |
| `bernoulliPMF(outcome, probability)` | Bernoulli probability for outcome `0` or `1` |
| `binomialPMF(trials, successes, probability)` | Binomial probability mass |
| `binomialCDF(trials, successes, probability)` | Probability of at most `successes` successes |
| `poissonPMF(count, rate)` | Poisson probability mass |
| `poissonCDF(count, rate)` | Probability of at most `count` events |

Probabilities must be in `[0, 1]`; distribution scales and rates must be
positive where required. `binomialCDF` uses a continuity-corrected normal
approximation when the binomial variance is at least one million.

## Interpolation and geometry

| Function | Description |
|---|---|
| `lerp(a, b, t)` | Clamped linear interpolation |
| `map(value, inMin, inMax, outMin, outMax)` | Map a value between numeric intervals |
| `map(items, fn)` | Apply a function to each array element |
| `step(edge, x)` | Return `0` below `edge`, otherwise `1` |
| `smoothstep(edge0, edge1, x)`, `smootherstep(edge0, edge1, x)` | Smooth interpolation curves |
| `easeInQuad(t)`, `easeOutQuad(t)`, `easeInOutQuad(t)` | Quadratic easing |
| `easeInCubic(t)`, `easeOutCubic(t)`, `easeInOutCubic(t)` | Cubic easing |
| `easeInSine(t)`, `easeOutSine(t)`, `easeInOutSine(t)` | Sinusoidal easing |
| `dist2D(x1, y1, x2, y2)`, `dist3D(x1, y1, z1, x2, y2, z2)` | Euclidean distance |
| `manhattan2D(x1, y1, x2, y2)` | Manhattan distance |
| `angleBetween(x1, y1, x2, y2)` | Direction angle in radians |
| `pointOnCircle(cx, cy, radius, angleRad)` | Return a point as `{ "x": ..., "y": ... }` |

## Numerical methods

| Function | Description |
|---|---|
| `derivative(fn, x, h = 0.000001)` | Central finite-difference derivative |
| `integrateSimpson(fn, lowerBound, upperBound, intervals = 1000)` | Composite Simpson integration; interval count must be even and at least 2 |
| `bisectRoot(fn, lowerBound, upperBound, tolerance = 1e-10, maxIterations = 100)` | Find a root in a sign-changing bracket |
| `newtonRoot(fn, derivativeFn, initial, tolerance = 1e-10, maxIterations = 100)` | Newton iteration using a caller-supplied derivative |

Root solvers raise `MathRangeError` if they fail to converge within the
iteration limit. Bisection requires the endpoint values to bracket a root.

## Vectors and matrices

### Vectors

`Vector2(x, y)` and `Vector3(x, y, z)` expose their components as fields.
Both provide `length()`, `normalize()`, `dot(peer)`, `distanceTo(peer)`,
`lerp(peer, t)`, `add(peer)`, `sub(peer)`, `mul(scalar)`, and `div(scalar)`.
`Vector2` also provides `angleTo(peer)`; `Vector3` provides `cross(peer)`.
`normalize()` mutates the vector and returns it; zero vectors cannot be
normalized.

### Matrices

`Matrix2x2(m00, m01, m10, m11)` provides `determinant()`, `inverse()`, and
`mulVector(vector)`.

`Matrix(rows)` accepts a non-empty rectangular array of numeric rows and
provides:

| Method | Description |
|---|---|
| `rowCount()`, `columnCount()`, `isSquare()` | Dimensions and shape |
| `get(rowIndex, columnIndex)` | Read an entry using zero-based indices |
| `transpose()` | Return the transposed matrix |
| `add(peer)`, `sub(peer)` | Element-wise operations on equal-shaped matrices |
| `scale(scalar)` | Multiply every entry by a scalar |
| `multiply(peer)` | Matrix product |
| `multiplyVector(vector)` | Matrix-vector product |
| `determinant()` | Determinant of a square matrix |
| `inverse()` | Inverse of a nonsingular square matrix |
| `solve(rhs)` | Solve a square linear system |

`Matrix3x3(rows)` and `Matrix4x4(rows)` enforce their respective dimensions and
inherit the `Matrix` methods. `identityMatrix(size)` returns an identity
`Matrix`. Elimination uses partial pivoting; singular operations raise
`MathSingularError`.

## Complex numbers and polynomials

`Complex(real, imag = 0)` (or `complex(real, imag = 0)`) creates a complex
number with `real` and `imag` fields. Its methods are `add(operand)`,
`sub(operand)`, `mul(operand)`, `div(operand)`, `magnitude()`, `argument()`,
`conjugate()`, `exp()`, `log()`, `pow(realExponent)`, `sin()`, and `cos()`.
Arithmetic methods accept either a real number or another `Complex` value.
Angles returned by `argument()` are in radians.

Polynomial functions accept coefficient arrays in descending degree order
(highest-degree term first):

| Function | Description |
|---|---|
| `polyEvaluate(coefficients, x)` | Evaluate using Horner's method |
| `polyDerivative(coefficients)` | Return derivative coefficients |
| `polyIntegral(coefficients, constant = 0)` | Return antiderivative coefficients |
| `polyAdd(left, right)` | Add two polynomials |
| `polyMultiply(left, right)` | Multiply two polynomials |
| `polyRoot(coefficients, lowerBound, upperBound, tolerance = 1e-10, maxIterations = 100)` | Find a bracketed real root |

## Errors and numeric limits

The package defines `MathError` and the specific subclasses
`MathArgumentError`, `MathDomainError`, `MathRangeError`,
`MathOverflowError`, and `MathSingularError`. Invalid arguments, undefined
domains, out-of-range values, overflow, and singular matrices raise these
model exceptions rather than string throws.

All integer algorithms use the interpreter's signed 64-bit integer range.
`factorial` is limited to 20 and `fibonacci` to index 92. `randInt` includes
both endpoints and rejects ranges wider than the generator's state space.
