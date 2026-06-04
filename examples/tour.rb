# A tour of features the cxx-ruby interpreter supports.

puts "== basics =="
x = 1 + 2 * 3
puts x                      # 7
puts "hello #{"wor" + "ld"} #{x * 2}"
puts 10 / 3, 10 % 3, 2 ** 10
puts 7.0 / 2

puts "== strings =="
s = "Ruby"
puts s.upcase, s.downcase, s.reverse, s.length
puts "a,b,c".split(",").inspect
puts "  trim me  ".strip
puts "na" * 4 + " batman"

puts "== arrays =="
a = [3, 1, 2, 5, 4]
puts a.sort.inspect
puts a.map { |n| n * n }.inspect
puts a.select(&:even?).inspect
puts a.reduce(0) { |sum, n| sum + n }
puts a.reduce(:+)
puts (1..5).to_a.inspect
puts [1, 2, 3].zip([4, 5, 6]).inspect

puts "== hashes =="
h = { "one" => 1, "two" => 2 }
h["three"] = 3
puts h.inspect
puts h.map { |k, v| "#{k}=#{v}" }.sort.inspect
puts h.select { |k, v| v.odd? }.inspect

puts "== control flow =="
(1..15).each do |i|
  if i % 15 == 0
    puts "FizzBuzz"
  elsif i % 3 == 0
    puts "Fizz"
  elsif i % 5 == 0
    puts "Buzz"
  else
    puts i
  end
end

puts "== methods & blocks =="
def fib(n)
  return n if n < 2
  fib(n - 1) + fib(n - 2)
end
puts (0..10).map { |n| fib(n) }.inspect

def repeat(times)
  times.times { |i| yield i }
end
repeat(3) { |i| puts "iter #{i}" }

puts "== classes =="
class Animal
  attr_accessor :name

  def initialize(name)
    @name = name
  end

  def speak
    "..."
  end

  def to_s
    "#{self.class.name}(#{@name}): #{speak}"
  end
end

class Dog < Animal
  def speak
    "Woof"
  end
end

class Cat < Animal
  def speak
    "Meow"
  end
end

[Dog.new("Rex"), Cat.new("Tom"), Animal.new("Thing")].each { |a| puts a }

puts "== comparable-ish =="
class Money
  attr_reader :cents
  def initialize(c) = @cents = c
  def <=>(other) = cents <=> other.cents
  def to_s = "$%.2f" % (cents / 100.0)
end
coins = [Money.new(250), Money.new(99), Money.new(1000)]
puts coins.sort_by(&:cents).map(&:to_s).inspect
puts coins.max_by(&:cents).to_s

puts "== exceptions =="
begin
  raise ArgumentError, "boom"
rescue ArgumentError => e
  puts "caught: #{e.message}"
end

def safe_div(a, b)
  a / b
rescue ZeroDivisionError
  "nope"
end
puts safe_div(10, 2)
puts safe_div(10, 0)

puts "== case =="
def kind(x)
  case x
  when Integer then "int"
  when String  then "str"
  when Array   then "arr"
  else "other"
  end
end
puts [42, "hi", [1], 3.14].map { |v| kind(v) }.inspect

puts "done"
