find . -type f \( -name "*.hpp" -o -name "*.cpp" \) \
  -not -path '*/.*' -not -path './build/*' -not -path './cmake-build-*' | sort | \
  awk '{print "\n// ==================== " $0 " ====================\n"; system("cat \"" $0 "\"")}' > bundle.txt