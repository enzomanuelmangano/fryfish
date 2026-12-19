require "json"

package = JSON.parse(File.read(File.join(__dir__, "package.json")))

Pod::Spec.new do |s|
  s.name         = "Fryfish"
  s.version      = package["version"]
  s.summary      = package["description"]
  s.homepage     = package["homepage"]
  s.license      = package["license"]
  s.authors      = package["author"]
  s.platforms    = { :ios => min_ios_version_supported }
  s.source       = { :git => "https://github.com/enzomanuelmangano/fryfish.git", :tag => "v#{s.version}" }

  s.source_files = "cpp/**/*.{h,hpp,cpp}"
  # Names like `types.h` are ours alone: nobody else may include them.
  s.private_header_files = "cpp/**/*.h"

  # All arithmetic: without the optimiser a move at 3100 takes a minute, so it
  # stays on in a debug build too.
  s.pod_target_xcconfig = { "GCC_OPTIMIZATION_LEVEL" => "3" }

  load "nitrogen/generated/ios/Fryfish+autolinking.rb"
  add_nitrogen_files(s)

  s.dependency "React-jsi"
  s.dependency "React-callinvoker"
  install_modules_dependencies(s)
end
